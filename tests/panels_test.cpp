// 只在未切换的独立桌面中调用本进程的 HWND。模拟启动、原生快捷键和音量，不改变系统。
#include "../src/panels.cpp"
#include <UIAutomation.h>
#include <cassert>
#include <cstdio>
Config g_cfg;
RECT FrameRect(HWND) { return {}; }
Sound g_sound;
static bool muted{};
static float level = .35f;
float Sound::Level(bool* m) { *m = muted; return level; }
void Sound::SetLevel(float v) { level = v; }
void Sound::ToggleMute() { muted = !muted; }
void Sound::Command(int) { assert(false); }
MediaInfo Sound::Media() { return {}; }

static void Pump(int ms = 40) {
    ULONGLONG stop = GetTickCount64() + ms;
    do {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m); DispatchMessageW(&m); g_gfx.Commit();
        }
        Sleep(3);
    } while (GetTickCount64() < stop);
}
static HWND ButtonOf(HWND h, const wchar_t* label) {
    auto b = FindWindowExW(h, nullptr, L"Button", label);
    if (!b || !IsWindowVisible(b)) {
        printf("button check failed first=%04x found=%d parent=%d focus=%d query_length=%d result_length=%d\n",
            (unsigned)*label, !!b, !!IsWindowVisible(h), GetDlgCtrlID(GetFocus()),
            GetWindowTextLengthW(GetDlgItem(h, Query)), GetWindowTextLengthW(GetDlgItem(h, Result)));
    }
    assert(b && IsWindowVisible(b));
    return b;
}
static void Press(HWND h, const wchar_t* label) {
    SendMessageW(ButtonOf(h, label), BM_CLICK, 0, 0);
    Pump();
}
static void CheckAutomation(HWND h, bool invokeResult = false) {
    // 同一进程也从 MTA 线程访问 UIA，界面线程继续处理 COM 消息。
    std::atomic_bool done = false;
    std::thread worker([&] {
        assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
        {
            winrt::com_ptr<IUIAutomation> ui;
            winrt::com_ptr<IUIAutomationElement> root;
            winrt::com_ptr<IUIAutomationCondition> any;
            winrt::com_ptr<IUIAutomationElementArray> fields;
            assert(SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(ui.put()))));
            assert(SUCCEEDED(ui->ElementFromHandle(h, root.put())));
            assert(SUCCEEDED(ui->CreateTrueCondition(any.put())));
            assert(SUCCEEDED(root->FindAll(TreeScope_Children, any.get(), fields.put())));
            int n = 0, edits = 0, buttons = 0;
            fields->get_Length(&n);
            for (int i = 0; i < n; ++i) {
                winrt::com_ptr<IUIAutomationElement> e;
                if (FAILED(fields->GetElement(i, e.put()))) continue;
                CONTROLTYPEID type{}; e->get_CurrentControlType(&type);
                if (type == UIA_EditControlTypeId) {
                    BSTR label{};
                    e->get_CurrentName(&label);
                    assert(label && wcscmp(label, Prompt) == 0);
                    SysFreeString(label);
                    winrt::com_ptr<IUIAutomationValuePattern> value;
                    if (SUCCEEDED(e->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(value.put()))) && value) {
                        ++edits;
                        BSTR query = SysAllocString(L"文档样本");
                        assert(query && SUCCEEDED(value->SetValue(query)));
                        SysFreeString(query);
                    }
                }
                if (type == UIA_ButtonControlTypeId) {
                    winrt::com_ptr<IUIAutomationInvokePattern> invoke;
                    BSTR name{}; e->get_CurrentName(&name);
                    if (name && *name && SUCCEEDED(e->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(invoke.put()))) && invoke)
                        ++buttons;
                    SysFreeString(name);
                }
            }
            printf("UI Automation: %d named buttons with Invoke, %d edits with Value\n", buttons, edits);
            assert(buttons >= 2 && edits == 1);
            if (invokeResult) {
                VARIANT match{};
                match.vt = VT_BSTR; match.bstrVal = SysAllocString(L"文档样本.txt");
                winrt::com_ptr<IUIAutomationCondition> byName;
                assert(SUCCEEDED(ui->CreatePropertyCondition(UIA_NamePropertyId, match, byName.put())));
                VariantClear(&match);
                winrt::com_ptr<IUIAutomationElement> result;
                for (int tries = 0; tries < 50 && !result; ++tries) {
                    Sleep(20);
                    assert(SUCCEEDED(root->FindFirst(TreeScope_Children, byName.get(), result.put())));
                }
                winrt::com_ptr<IUIAutomationInvokePattern> click;
                assert(result && SUCCEEDED(result->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(click.put()))));
                assert(click && SUCCEEDED(click->Invoke()));
            }
        }
        CoUninitialize(); done = true;
    });
    for (int i = 0; i < 250 && !done; ++i) Pump(40);
    assert(done); worker.join(); Pump();
    if (!invokeResult) ButtonOf(h, L"文档样本.txt");
}
int wmain() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    auto name = L"QiDockPanelsTest" + std::to_wstring(GetCurrentProcessId());
    HDESK d = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, DESKTOP_CREATEWINDOW | DESKTOP_CREATEMENU |
        DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS | DESKTOP_ENUMERATE, nullptr);
    if (!d || !SetThreadDesktop(d) || FindWindowW(L"Progman", nullptr) || FindWindowW(L"QiDockInput", nullptr)) return 7;
    if (FAILED(OleInitialize(nullptr))) return 9;
    std::thread([] { Sleep(45000); puts("panel test timeout"); ExitProcess(84); }).detach();
    // 与主程序一样保留常驻主窗口。独立桌面没有 Explorer，在销毁最后一个窗口时
    // 系统输入法会等待此桌面的文本服务监视器退出，影响后续用例。
    HWND owner = CreateWindowW(L"STATIC", L"QiDock test host", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    assert(owner);
    g_gfx.Init(); g_gfx.animate = false;
    MonitorInfo m;
    m.rc = { -1920, 0, 0, 1080 };
    AppInfo file; file.name = L"文档样本.txt"; file.exe = L"Z:\\示例\\文档样本.txt";
    for (int i = 0; i < 8; ++i) {
        AppInfo a; a.name = L"Test pin " + std::to_wstring(i); a.exe = L"C:\\QiDockPanelTest" + std::to_wstring(i) + L"\\cmd.exe";
        g_cfg.pins.push_back(a);
    }
    AppInfo launched;
    vector<PanelKind> native;
    Panels panels([&](auto k) { native.push_back(k); }, [&](auto& a) { launched = a; });
    auto show = [&](PanelKind k, bool top = false) {
        auto pt = POINT{ top ? -1900 : -50, top ? 40 : 980 };
        Look look; look.dark = top; look.solid = m.dpi == 192;
        assert(panels.Toggle(k, pt, m, look, { file }));
        Pump(120);
        HWND h = FindWindowW(L"QiGlassPanel", nullptr);
        RECT r{};
        assert(h && IsWindowVisible(h) && GetWindowRect(h, &r));
        assert(r.left >= m.rc.left && r.right <= 0 && r.top >= 0 && r.bottom <= 1080);
        assert(GetAncestor(h, GA_ROOT) == h);
        return h;
    };
    auto h = show(PanelKind::Search);
    HWND input = GetDlgItem(h, Query);
    assert(input && GetFocus() == input);
    CheckAutomation(h);
    SendMessageW(input, WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(input, WM_KEYDOWN, VK_RETURN, 0);
    SendMessageW(input, WM_IME_ENDCOMPOSITION, 0, 0);
    Pump();
    assert(launched.exe.empty() && IsWindowVisible(h));
    SendMessageW(input, WM_KEYDOWN, VK_RETURN, 0);
    Pump(); assert(!IsWindowVisible(h) && launched.exe == file.exe);
    puts("Unicode input, composition and Enter passed");
    launched = {};
    h = show(PanelKind::Search);
    CheckAutomation(h, true);
    assert(launched.exe == file.exe && !IsWindowVisible(h));
    puts("UI Automation find by name, Value and Invoke passed");
    h = show(PanelKind::Start, true);
    Press(h, L"全部应用"); Press(h, L"下一页");
    Press(h, L"Test pin 7"); assert(launched.exe == g_cfg.pins[7].exe);
    h = show(PanelKind::Start); Press(h, L"下载"); assert(launched.args == L"shell:Downloads");
    h = show(PanelKind::Search); input = GetDlgItem(h, Query);
    SetWindowTextW(input, L"TEST PIN"); Pump();
    SendMessageW(input, WM_KEYDOWN, VK_DOWN, 0);
    SendMessageW(input, WM_KEYDOWN, VK_RETURN, 0); Pump();
    assert(launched.exe == g_cfg.pins[1].exe);
    h = show(PanelKind::Quick);
    Press(h, L"静音"); assert(muted);
    HWND slider = GetDlgItem(h, Volume); assert(slider);
    SendMessageW(slider, TBM_SETPOS, TRUE, 65);
    SendMessageW(h, WM_HSCROLL, TB_THUMBPOSITION, (LPARAM)slider); Pump();
    assert(level == .65f);
    Press(h, L"蓝牙"); assert(launched.exe == L"ms-settings:bluetooth");
    h = show(PanelKind::Calendar);
    Press(h, L"上个月"); Press(h, L"下个月"); Press(h, L"今天"); Press(h, L"日期和时间设置");
    assert(launched.exe == L"ms-settings:dateandtime");
    puts("Start, pagination, arrows, mock volume, settings and calendar passed");
    for (UINT dpi : { 96, 144, 192 }) {
        m.dpi = dpi;
        for (auto k : { PanelKind::Start, PanelKind::Search, PanelKind::Quick, PanelKind::Calendar }) {
            h = show(k, dpi == 144);
            Press(h, originals[(int)k]);
            assert(!IsWindowVisible(h) && native.back() == k);
        }
    }
    assert(native.size() == 12);
    h = show(PanelKind::Search);
    SendMessageW(GetDlgItem(h, Query), WM_KEYDOWN, VK_ESCAPE, 0); Pump();
    assert(!IsWindowVisible(h));
    h = show(PanelKind::Calendar);
    HWND other = CreateWindowW(L"STATIC", L"Test", WS_POPUP | WS_VISIBLE, 0, 0, 40, 40, nullptr, nullptr, nullptr, nullptr);
    assert(other); SetActiveWindow(other); Pump();
    assert(!IsWindowVisible(h)); DestroyWindow(other);
    panels.Dismiss();
    assert(!FindWindowW(L"QiGlassPanel", nullptr));
    puts("Native routes, 96/144/192 DPI, Esc, deactivation and cleanup passed");
    return 0;
}
