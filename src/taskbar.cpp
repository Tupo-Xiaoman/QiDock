// 收起和恢复 Windows 原任务栏。只用公开的窗口消息，不改系统文件，也不注入。
#include "common.h"
#include <shellapi.h>
#include <UIAutomation.h>
#include <dwmapi.h>
#include <atomic>
#include <thread>
#include <winrt/base.h>

namespace taskbar {

static std::atomic<bool> s_hidden{ false }, s_reveal{ false };
static std::atomic<bool> s_borrow{ false };         // 正在借用任务栏打开后台图标面板
static std::jthread s_tray;
static winrt::handle s_guard;
static HANDLE s_watch{};
static int s_original = -1;

static vector<HWND> Bars() {
    vector<HWND> v;
    if (HWND h = FindWindowW(L"Shell_TrayWnd", nullptr)) v.push_back(h);
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr));) v.push_back(h);
    return v;
}
static int State() { APPBARDATA d{ sizeof d }; return (int)SHAppBarMessage(ABM_GETSTATE, &d); }
static void SetState(int s) {
    APPBARDATA d{ sizeof d };
    d.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    d.lParam = s;
    SHAppBarMessage(ABM_SETSTATE, &d);
}

static void Ghost(HWND h, bool on) {               // 全透明 / 还原。还原时连同我们加上的样式一起去掉
    static const wchar_t* mark = L"QiDockGhost";
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (on) {
        if (ex & WS_EX_LAYERED) return;           // 已有的透明样式可能来自其他程序
        if (!SetPropW(h, mark, (HANDLE)1)) return;
        SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        SetLayeredWindowAttributes(h, 0, 0, LWA_ALPHA);
    } else {
        if (!GetPropW(h, mark)) return;
        BYTE a = 255; DWORD f = 0;
        if (GetLayeredWindowAttributes(h, nullptr, &a, &f) && (f & LWA_ALPHA) && a == 0) SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
        if (RemovePropW(h, mark)) SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~WS_EX_LAYERED);
    }
}

bool IsTaskbar(HWND h) {
    wchar_t c[64]{};
    GetClassNameW(h, c, 64);
    return !wcscmp(c, L"Shell_TrayWnd") || !wcscmp(c, L"Shell_SecondaryTrayWnd");
}

bool Hide() {
    // 先把原状态写进文件再动手：哪怕中途崩溃，也知道该恢复成什么样
    if (!s_guard || WaitForSingleObject(s_guard.get(), 0) != WAIT_TIMEOUT) return false;
    int orig = g_cfg.TaskbarDirty();
    if (orig < -1) return false;
    if (s_original < 0) s_original = orig < 0 ? State() : orig;
    if ((!s_hidden || orig != s_original) && !g_cfg.SetTaskbarDirty(s_original)) return false;
    SetState(State() | ABS_AUTOHIDE);         // 让最大化的窗口能用满整块屏幕
    s_hidden = true;
    s_reveal = false;
    HideAgain();
    return true;
}
void HideAgain() {
    if (!s_hidden || s_reveal || s_borrow) return;
    for (HWND h : Bars()) if (IsWindowVisible(h)) ShowWindowAsync(h, SW_HIDE);
}
void Restore(bool keepGuard) {
    if (!keepGuard && s_watch) { UnregisterWaitEx(s_watch, INVALID_HANDLE_VALUE); s_watch = nullptr; }
    if (s_tray.joinable()) { s_tray.request_stop(); s_tray.join(); }
    s_reveal = false;
    int orig = s_original >= 0 ? s_original : g_cfg.TaskbarDirty();
    if (!s_hidden.exchange(false) && orig < 0) return;
    for (HWND h : Bars()) { Ghost(h, false); ShowWindowAsync(h, SW_SHOWNA); }
    if (orig >= 0) SetState(orig);
    if (orig >= 0 && FindWindowW(L"Shell_TrayWnd", nullptr) && ((State() ^ orig) & ABS_AUTOHIDE) == 0)
        g_cfg.SetTaskbarDirty(-1);
    s_original = -1;
}
void Reveal(bool on) {
    s_reveal = on;
    if (!on) { HideAgain(); return; }
    for (HWND h : Bars()) ShowWindow(h, SW_SHOWNA);
    if (HWND h = FindWindowW(L"Shell_TrayWnd", nullptr)) SetForegroundWindow(h);
}
bool Revealed() { return s_reveal; }

// ---- 后台图标面板：用的就是系统自带的那个，只是换到图标上方弹出 ----
static HWND Overflow() { return FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr); }
bool TrayOpen() {
    HWND h = Overflow();
    int cloaked = 0;
    if (h) DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    return h && IsWindowVisible(h) && !cloaked;
}
static bool PressChevron(HWND bar) {                // 通过无障碍接口按一下系统的“显示隐藏的图标”
    winrt::com_ptr<IUIAutomation> ui;
    winrt::com_ptr<IUIAutomationElement> root, btn;
    winrt::com_ptr<IUIAutomationCondition> a, b, both;
    winrt::com_ptr<IUIAutomationInvokePattern> inv;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(ui.put())))) return false;
    if (auto timed = ui.try_as<IUIAutomation2>()) {
        timed->put_ConnectionTimeout(400);
        timed->put_TransactionTimeout(600);
    }
    if (FAILED(ui->ElementFromHandle(bar, root.put())) || !root) return false;
    VARIANT v; v.vt = VT_BSTR;
    v.bstrVal = SysAllocString(L"SystemTrayIcon");
    ui->CreatePropertyCondition(UIA_AutomationIdPropertyId, v, a.put());
    VariantClear(&v);
    v.vt = VT_BSTR; v.bstrVal = SysAllocString(L"SystemTray.NormalButton");
    ui->CreatePropertyCondition(UIA_ClassNamePropertyId, v, b.put());
    VariantClear(&v);
    if (!a || !b || FAILED(ui->CreateAndCondition(a.get(), b.get(), both.put())) || !both) return false;
    root->FindFirst(TreeScope_Descendants, both.get(), btn.put());
    return btn && SUCCEEDED(btn->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(inv.put()))) && inv && SUCCEEDED(inv->Invoke());
}
void ToggleTray(POINT at, bool below, HWND notify, UINT failMsg) {
    HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!bar || !s_hidden || s_borrow.exchange(true)) return;
    try {
    s_tray = std::jthread([=](std::stop_token stop) {
        bool was = TrayOpen(), ok = false;
        HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        // 任务栏要真的滑出来，那个按钮才存在。让它全透明地滑出来，用户看不到闪烁
        bool lent = !IsWindowVisible(bar);
        if (lent && !stop.stop_requested()) { Ghost(bar, true); ShowWindowAsync(bar, SW_SHOWNA); }
        if (!stop.stop_requested() && (!SetForegroundWindow(bar) || GetForegroundWindow() != bar)) {
            INPUT in[4]{};
            WORD k[] = { VK_LWIN, 'B', 'B', VK_LWIN };
            for (int i = 0; i < 4; i++) { in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = k[i]; in[i].ki.dwFlags = i > 1 ? KEYEVENTF_KEYUP : 0; }
            SendInput(4, in, sizeof(INPUT));
        }
        auto start = GetTickCount64();
        for (int i = 0; i < 25 && !stop.stop_requested() && GetTickCount64() - start < 1500 && SUCCEEDED(init); i++) {
            if ((ok = PressChevron(bar))) break;
            Sleep(20);
        }
        if (ok && !was && !stop.stop_requested()) {
            for (int i = 0; i < 200 && !stop.stop_requested() && !TrayOpen(); i++) Sleep(5);
            ok = TrayOpen();
            HWND o = Overflow();
            MONITORINFO mi{ sizeof mi };
            if (!GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi)) ok = false;
            for (int i = 0; ok && i < 12 && !stop.stop_requested(); i++) {
                RECT r{};
                if (!o || !GetWindowRect(o, &r)) break;
                int w = r.right - r.left, h = r.bottom - r.top;
                int x = std::clamp((int)at.x - w / 2, (int)mi.rcMonitor.left + 8, std::max((int)mi.rcMonitor.left + 8, (int)mi.rcMonitor.right - w - 8));
                int y = below ? at.y : at.y - h;
                if (r.left != x || r.top != y) SetWindowPos(o, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                Sleep(12);
            }
        }
        if (lent) {
            if (!stop.stop_requested() && s_hidden && !s_reveal) {
                ShowWindowAsync(bar, SW_HIDE);
                for (int i = 0; i < 60 && !stop.stop_requested() && !s_reveal && IsWindowVisible(bar); i++) Sleep(5);     // 真藏好了才去掉透明，不然会闪一下
            }
            Ghost(bar, false);
        }
        if (SUCCEEDED(init)) CoUninitialize();
        if (!ok && !stop.stop_requested()) PostMessageW(notify, failMsg, 0, 0);
        s_borrow = false;
    });
    } catch (...) {
        s_borrow = false;
        PostMessageW(notify, failMsg, 0, 0);
    }
}

// 守护进程：平时一直睡着，只在主程序消失后醒来，把任务栏还回去。
static wstring ReadyName(DWORD pid) { return L"Local\\QiDock.GuardReady." + std::to_wstring(pid); }
int RunGuard(DWORD pid) {
    winrt::handle p{ OpenProcess(SYNCHRONIZE, FALSE, pid) };
    winrt::handle ready{ OpenEventW(EVENT_MODIFY_STATE, FALSE, ReadyName(pid).c_str()) };
    // 新一轮启动必须等上一轮守护完成还原，不能在新实例已隐藏任务栏后再把它显示出来。
    winrt::handle owner{ CreateMutexW(nullptr, FALSE, L"Local\\QiDock.GuardOwner") };
    if (!p || !ready || !owner) return 1;
    HANDLE handles[]{ p.get(), owner.get() };
    DWORD lock = WaitForMultipleObjects(2, handles, FALSE, 4000);
    if (lock != WAIT_OBJECT_0 + 1 && lock != WAIT_ABANDONED_0 + 1) return 1;
    if (!SetEvent(ready.get()) || WaitForSingleObject(p.get(), INFINITE) != WAIT_OBJECT_0) {
        ReleaseMutex(owner.get());
        return 1;
    }
    if (g_cfg.TaskbarDirty() >= 0) {
        deskicons::Show();
        Restore();
    }
    ReleaseMutex(owner.get());
    return 0;
}
bool StartGuard(HWND notify) {
    DWORD pid = GetCurrentProcessId();
    winrt::handle ready{ CreateEventW(nullptr, TRUE, FALSE, ReadyName(pid).c_str()) };
    if (!ready || GetLastError() == ERROR_ALREADY_EXISTS) return false;
    wchar_t exe[1024]{};
    DWORD len = GetModuleFileNameW(nullptr, exe, 1024);
    if (!len || len >= 1024) return false;
    wstring cmd = L"\"" + wstring(exe) + L"\" --guard " + std::to_wstring(pid);
    STARTUPINFOW si{ sizeof si };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    winrt::handle child{ pi.hProcess };
    HANDLE waits[]{ child.get(), ready.get() };
    // 子进程必须已拿到主进程的同步句柄，仅创建成功还不够。
    if (WaitForMultipleObjects(2, waits, FALSE, 5000) != WAIT_OBJECT_0 + 1) return false;
    // 守护提前退出时主程序也要还原，不能在没有保护的情况下继续隐藏任务栏。
    if (notify && !RegisterWaitForSingleObject(&s_watch, child.get(),
        [](void* h, BOOLEAN) { PostMessageW((HWND)h, WM_CLOSE, 0, 0); }, notify, INFINITE, WT_EXECUTEONLYONCE)) return false;
    s_guard = std::move(child);
    return true;
}

}
