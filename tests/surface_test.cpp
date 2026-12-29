// 只在独立且不可见的 Win32 桌面上运行，不切换桌面或模拟全局输入。
// 测试版将两个已知目录重定向到新建的临时目录，拦截弹出菜单的选择，不启动常驻程序。
#define QIDOCK_DESKTOP_TEST
#include "../src/widgets.h"
#include "../src/desktop.h"
#include "../src/helper.h"
#include <commctrl.h>
#include <shlobj.h>
#include <shlguid.h>
#include <filesystem>
#include <cstdio>
#include <fstream>
#define VERIFY(x) do { if (!(x)) { fprintf(stderr, "Failed line %d: %s (win32=%lu)\n", __LINE__, #x, GetLastError()); ExitProcess(2); } } while (0)

namespace fs = std::filesystem;
static fs::path root, home, shared;
#include "recycle_fixture.h"
static int choice = 0;
static HRESULT TestFolder(REFKNOWNFOLDERID id, DWORD, HANDLE, PWSTR* out) {
    VERIFY(id == FOLDERID_Desktop || id == FOLDERID_PublicDesktop);
    auto& dir = id == FOLDERID_Desktop ? home : shared;
    auto n = dir.wstring().size() + 1;
    *out = (PWSTR)CoTaskMemAlloc(n * sizeof(wchar_t));
    wcscpy_s(*out, n, dir.c_str());
    return S_OK;
}
static UINT Pick(HMENU menu, UINT, int, int, HWND owner, LPTPMPARAMS) {
    UINT cmd = 0;
    if (choice == 10 || choice == 11) {
        int renames = 0;
        bool copy = false, cut = false, properties = false;
        for (int i = 0; i < GetMenuItemCount(menu); ++i) {
            wchar_t label[256]{};
            GetMenuStringW(menu, i, label, 256, MF_BYPOSITION);
            wstring s = label;
            if (s.starts_with(L"重命名")) {
                VERIFY(s.find(L"F2") != wstring::npos && !(GetMenuState(menu, i, MF_BYPOSITION) & (MF_DISABLED | MF_GRAYED)));
                ++renames; cmd = GetMenuItemID(menu, i);
            }
            if (s.starts_with(L"复制(")) copy = true;
            if (s.starts_with(L"剪切(")) cut = true;
            if (s.starts_with(L"属性(")) properties = true;
        }
        VERIFY(renames == 1 && cmd && cmd != UINT(-1));
        if (choice == 11) VERIFY(copy && cut && properties);
        return cmd;
    }
    if (choice == 9) {
        for (int i = 0; i < GetMenuItemCount(menu); ++i) {
            wchar_t label[180]{};
            GetMenuStringW(menu, i, label, 180, MF_BYPOSITION);
            auto s = wstring(label);
            if (s.starts_with(L"删除(&D)") || s.starts_with(L"删除（移到回收站）")) {
                cmd = GetMenuItemID(menu, i); break;
            }
        }
        VERIFY(cmd >= 1000 && cmd <= 0x7000);
        return cmd;
    }
    if (choice == 6 || choice == 7 || choice == 8) {
        bool external = false;
        for (int i = 0; i < GetMenuItemCount(menu); ++i) {
            wchar_t label[180]{};
            GetMenuStringW(menu, i, label, 180, MF_BYPOSITION);
            auto s = wstring(label);
            VERIFY(!s.starts_with(L"删掉这个盒子") && !s.starts_with(L"改名字"));
            if (s.starts_with(L"从盒子里拿掉")) {
                external = true;
                if (choice == 7) cmd = GetMenuItemID(menu, i);
            }
            if (s.find(L"移到回收站") != wstring::npos) {
                VERIFY(choice != 7 && s.starts_with(L"删除"));
                if (choice == 8) VERIFY(s.starts_with(L"删除快捷方式"));
                cmd = GetMenuItemID(menu, i);
            }
        }
        VERIFY(cmd && cmd != UINT(-1) && external == (choice == 7));
        return cmd;
    }
    int news = 0;
    bool more = false, collect = false;
    for (int i = 0; i < GetMenuItemCount(menu); ++i) {
        wchar_t text[180]{};
        GetMenuStringW(menu, i, text, 180, MF_BYPOSITION);
        if (wstring(text).starts_with(L"显示更多选项")) more = true;
        if (wstring(text) == L"放入收纳盒") { collect = true; continue; }
        if (!wstring(text).starts_with(L"新建")) continue;
        auto sub = GetSubMenu(menu, i);
        if (!sub) continue;
        ++news;
        SendMessageW(owner, WM_INITMENUPOPUP, (WPARAM)sub, MAKELPARAM(i, 0));
        for (int k = 0; k < GetMenuItemCount(sub); ++k) {
            wchar_t s[160]{}; GetMenuStringW(sub, k, s, 160, MF_BYPOSITION);
            if (((choice == 1 || choice == 5) && wstring(s).starts_with(L"文件夹(")) || (choice == 2 && wstring(s) == L"文本文档"))
                cmd = GetMenuItemID(sub, k);
        }
        SendMessageW(owner, WM_UNINITMENUPOPUP, (WPARAM)sub, 0);
    }
    if (choice == 4) { VERIFY(collect); return 1; }
    VERIFY(news == 1 && (more || choice == 5));
    if (choice) VERIFY(cmd >= desktop::NewMenu::first && cmd <= desktop::NewMenu::last);
    return cmd;
}
static HINSTANCE NoLaunch(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, int) { ExitProcess(19); }
static HRESULT NoEdit(PCIDLIST_ABSOLUTE, UINT, PCUITEMID_CHILD_ARRAY, DWORD) { ExitProcess(20); }
static winrt::com_ptr<IDataObject> testData;
static HRESULT TestData(IDataObject** data) {
    VERIFY(testData);
    testData.copy_to(data);
    return S_OK;
}
#define OleGetClipboard TestData
#define TrackPopupMenuEx Pick
#define SHGetKnownFolderPath TestFolder
#define ShellExecuteW NoLaunch
#define SHOpenFolderAndSelectItems NoEdit
#define MessageBoxW Confirm
#define CoCreateInstance TestCreate
#include "../src/desktop.cpp"
#undef CoCreateInstance
#undef MessageBoxW
#include "../src/widgets.cpp"
#include "../src/surface.cpp"
#include "../src/boxfiles.cpp"
#undef TrackPopupMenuEx
#undef SHGetKnownFolderPath
#undef ShellExecuteW
#undef SHOpenFolderAndSelectItems
#undef OleGetClipboard
bool g_test = false;
static void Pump(int delay = 100) {
    auto until = GetTickCount64() + delay;
    do {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(8);
    } while (GetTickCount64() < until);
}
struct DesktopFixture {
    static void Run() {
        MonitorInfo monitor{};
        monitor.id = L"screen"; monitor.rc = { 0,0,1920,1080 };
        auto keep = (home / L"保留的位置").wstring();
        VERIFY(fs::create_directory(keep));
        g_cfg.path = (root / L"test.ini").wstring();
        VERIFY(g_cfg.Load() && g_cfg.firstRun && g_cfg.Save());
        g_cfg.made = true; g_cfg.boxes = { { 0, L"已有分类", {keep} } };
        g_cfg.cards = { {100, 2, 2} };
        g_cfg.places[L"screen"] = L"24h|100,0,0,2,2";
        VERIFY(g_cfg.SaveBoxes(true) && !g_cfg.oldIcons);
        auto places = g_cfg.places;
        Desk d(monitor, { false,true,true,false }, 990);
        auto h = d.input_;
        VERIFY(h && d.menuOwner_ && !deskicons::List() && d.tiles_.empty() && g_cfg.loose.empty());
        d.beat_ = 0;
        d.selecting_ = true;
        SendMessageW(h, WM_INK, 0, 0);
        VERIFY(d.inkPending_);
        SendMessageW(h, WM_TIMER, T_PERF, 0);
        VERIFY(d.inkPending_);
        d.selecting_ = false;
        SendMessageW(h, WM_TIMER, T_PERF, 0);
        VERIFY(!d.inkPending_ && g_cfg.places == places);
        d.beat_ = 4;
        puts("desktop OK: deferred wallpaper contrast refresh, layout unchanged");
        auto send = [&](UINT m, int x, int y, WPARAM w = 0) { SendMessageW(h, m, w, MAKELPARAM(x, y)); };
        auto findEdit = [&]() {
            for (int j = 0; j < 35; ++j) {
                Pump(25);
                if (auto e = FindWindowW(L"Edit", nullptr); e && GetWindow(e, GW_OWNER) == (d.menuOwner_ ? d.menuOwner_ : d.boxOwner_)) return e;
            }
            return (HWND)nullptr;
        };
        auto name = [&](const wchar_t* value, bool cancel = false) {
            auto e = findEdit(); VERIFY(e);
            RECT r{}; VERIFY(GetWindowRect(e, &r) && r.right > r.left && r.top > 0);
            SetWindowTextW(e, value);
            SendMessageW(e, WM_KEYDOWN, cancel ? VK_ESCAPE : VK_RETURN, 0); Pump();
        };
        send(WM_RBUTTONUP, 790, 430); Pump();
        VERIFY(d.tiles_.empty() && g_cfg.loose.empty());
        choice = 1; send(WM_RBUTTONUP, 790, 430);
        name(L"项目资料");
        VERIFY(fs::is_directory(home / L"项目资料") && d.tiles_.size() == 1 && g_cfg.loose.size() == 1);
        VERIFY(abs(Center(d.tiles_[0].rc).x - 790) < 100 && abs(Center(d.tiles_[0].rc).y - 430) < 100);
        choice = 2; send(WM_RBUTTONUP, 985, 510);
        name(L"记录.txt");
        VERIFY(fs::is_regular_file(home / L"记录.txt") && d.tiles_.size() == 2);
        desktop::Activate(d.menuOwner_);
        SendMessageW(d.menuOwner_, WM_KEYDOWN, VK_F2, 0);
        name(L"取消测试.txt", true);
        VERIFY(!fs::exists(home / L"取消测试.txt") && fs::exists(home / L"记录.txt"));
        desktop::Activate(d.menuOwner_);
        SendMessageW(d.menuOwner_, WM_KEYDOWN, VK_F2, 0);
        name(L"新记录.txt");
        VERIFY(fs::exists(home / L"新记录.txt") && !fs::exists(home / L"记录.txt"));
        puts("desktop OK: compact menu, real New folder/text, in-place naming, F2 and Esc");
        choice = 11;
        auto onFile = Center(d.tiles_[1].rc);
        send(WM_RBUTTONUP, onFile.x, onFile.y);
        name(L"新记录 2.txt");
        VERIFY(fs::exists(home / L"新记录 2.txt") && !fs::exists(home / L"新记录.txt"));
        puts("file menu OK: loose file right-click rename and Windows copy/cut/properties");
        auto first = Center(d.tiles_[0].rc);
        send(WM_LBUTTONDOWN, first.x, first.y, MK_LBUTTON);
        send(WM_MOUSEMOVE, 600, 355, 0);
        send(WM_LBUTTONUP, 600, 355);
        VERIFY(abs(Center(d.tiles_[0].rc).x - first.x) > 100 && !d.selecting_);
        auto loose = g_cfg.loose;
        send(WM_LBUTTONDOWN, 420, 200, MK_LBUTTON);
        send(WM_MOUSEMOVE, 1200, 650, MK_LBUTTON);
        send(WM_LBUTTONUP, 1200, 650);
        VERIFY(d.Selected().size() == 2 && !d.selecting_);
        puts("desktop OK: drag and marquee");
        d.SetNative(true);
        VERIFY(!d.menuOwner_ && g_cfg.oldIcons && d.tiles_.empty());
        HRGN region = CreateRectRgn(0,0,0,0);
        auto* box = d.At(100);
        VERIFY(box && GetWindowRgn(h, region) > NULLREGION && !PtInRegion(region, 790,430) &&
            PtInRegion(region, (int)box->x + 40, (int)box->y + 40));
        d.SetEdit(true); VERIFY(GetWindowRgn(h, region) > NULLREGION && !PtInRegion(region, 790,430)); d.SetEdit(false);
        d.Open(*box); VERIFY(GetWindowRgn(h, region) > NULLREGION && !PtInRegion(region, 790,430)); d.ClosePopup();
        VERIFY(fs::create_directory(home / L"原生新建")); d.RefreshItems();
        VERIFY(d.tiles_.empty() && g_cfg.loose.size() == 3);
        d.SetNative(false);
        VERIFY(d.menuOwner_ && !g_cfg.oldIcons && d.tiles_.size() == 3 && GetWindowRgn(h, region) == ERROR);
        DeleteObject(region);
        for (size_t i = 0; i < loose.size(); ++i)
            VERIFY(g_cfg.loose[i].path == loose[i].path && g_cfg.loose[i].x == loose[i].x && g_cfg.loose[i].y == loose[i].y);
        puts("desktop OK: native blank hit area including edit and popup, round trip and external create");
        auto t = d.tiles_[0]; auto from = Center(t.rc);
        send(WM_LBUTTONDOWN, from.x, from.y, MK_LBUTTON);
        send(WM_MOUSEMOVE, (int)box->x + 40, (int)box->y + 40);
        send(WM_LBUTTONUP, (int)box->x + 40, (int)box->y + 40);
        VERIFY(d.tiles_.size() == 2 && g_cfg.boxes[0].items.size() == 2 && g_cfg.boxes[0].items[1] == t.path);
        d.ReturnFile(t.path, 0);
        VERIFY(d.tiles_.size() == 3 && g_cfg.boxes[0].items.size() == 1 && g_cfg.boxes[0].items[0] == keep);
        choice = 4;
        d.selected_ = { t.path }; d.FileMenu(from);
        VERIFY(d.tiles_.size() == 2 && g_cfg.boxes[0].items.size() == 2);
        d.ReturnFile(t.path, 0);
        fs::rename(home / L"原生新建", home / L"原生改名"); d.RefreshItems();
        VERIFY(g_cfg.loose.size() == 3 && g_cfg.places == places && g_cfg.boxes[0].items[0] == keep);
        Config check; check.path = g_cfg.path;
        VERIFY(check.Load() && !check.oldIcons && check.loose.size() == 3 && check.places == places);
        VERIFY(check.boxes[0].items == vector<wstring>{keep});
        puts("desktop OK: drag to box, return, Shell file menu, external rename, saved positions and boxes");
        d.BackgroundMenu({ 804,680 }, true);
        name(L"快捷新建");
        VERIFY(fs::is_directory(home / L"快捷新建") && d.tiles_.size() == 4);
        puts("desktop OK: shortcut folder");
        auto source = root / L"粘贴项目.txt";
        { std::ofstream out(source); out << "test body"; }
        auto items = desktop::Selection({source.wstring()});
        VERIFY(items && SUCCEEDED(items->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(testData.put()))));
        d.PasteAt({1100,590}); Pump(350); d.RefreshItems();
        VERIFY(fs::exists(home / source.filename()) && fs::exists(source) && fs::file_size(home / source.filename()) == 9);
        testData = nullptr;
        auto extra = root / L"从外部复制.txt";
        { std::ofstream out(extra); out << "external"; }
        VERIFY(desktop::CopyHere(d.menuOwner_, {extra.wstring()}));
        Pump(230); d.RefreshItems();
        VERIFY(fs::exists(home / extra.filename()) && fs::exists(extra) && d.tiles_.size() == 6);
        auto files = desktop::Selection({(home / extra.filename()).wstring(), (home / source.filename()).wstring()});
        desktop::ShellBackground shell;
        VERIFY(files && SUCCEEDED(files->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(shell.shell.put()))));
        HMENU native = CreatePopupMenu();
        shell.Attach(d.menuOwner_, native);
        std::set<std::string> verbs;
        for (int n = 0; n < GetMenuItemCount(native); ++n) {
            UINT id = GetMenuItemID(native, n);
            char command[80]{};
            if (id >= shell.first && id < shell.end &&
                SUCCEEDED(shell.shell->GetCommandString(id-shell.first, GCS_VERBA, nullptr, command, sizeof command)))
                verbs.insert(command);
        }
        DestroyMenu(native);
        VERIFY(verbs.contains("copy") && verbs.contains("cut") && verbs.contains("delete") && verbs.contains("properties"));
        puts("desktop OK: isolated data object paste, external copy, multi-file Shell verbs");
        Config reloaded; reloaded.path = g_cfg.path; VERIFY(reloaded.Load());
        VERIFY(reloaded.loose.size() == g_cfg.loose.size() && reloaded.places == places);
        for (size_t i = 0; i < reloaded.loose.size(); ++i)
            VERIFY(reloaded.loose[i].path == g_cfg.loose[i].path && reloaded.loose[i].x == g_cfg.loose[i].x &&
                reloaded.loose[i].y == g_cfg.loose[i].y);
        puts("desktop OK: reload preserves all loose coordinates");
        choice = 5;
        d.Menu(*box, -1, { (LONG)box->x + 12, (LONG)(box->y + box->h - 14) });
        name(L"盒内新建");
        VERIFY(g_cfg.boxes[0].items.size() == 2 && g_cfg.boxes[0].items[0] == keep &&
            g_cfg.boxes[0].items[1] == (home / L"盒内新建").wstring() && d.tiles_.size() == 6);
        d.SetNative(true);
        fs::rename(home / L"盒内新建", home / L"外部改名");
        d.RefreshItems(); d.SetNative(false);
        VERIFY(g_cfg.boxes[0].items.size() == 2 && g_cfg.boxes[0].items[0] == keep &&
            g_cfg.boxes[0].items[1] == (home / L"外部改名").wstring() && d.tiles_.size() == 6);
        VERIFY(fs::remove(home / L"外部改名"));
        VERIFY(fs::create_directory(home / L"同类新文件"));
        d.RefreshItems();
        VERIFY(g_cfg.boxes[0].items[1] == (home / L"外部改名").wstring() && d.tiles_.size() == 7);
        puts("desktop OK: create inside box, native rename, no replacement of a missing boxed item");
        choice = 11;
        auto preview = box->cells.front().v.Offset();
        send(WM_RBUTTONUP, (int)(box->x + preview.x + 10), (int)(box->y + preview.y + 10));
        name(L"小盒子右键改名");
        VERIFY(fs::is_directory(home / L"小盒子右键改名") && !fs::exists(keep));
        VERIFY(g_cfg.boxes[0].items[0] == (home / L"小盒子右键改名").wstring());
        VERIFY(g_cfg.boxes[0].items.size() == 2 && g_cfg.places == places);
        d.Open(*box);
        auto& expanded = d.cards_.back();
        auto off = expanded.cells.front().v.Offset();
        auto clickFile = [&](int x, int y, WPARAM modifier = 0) {
            send(WM_LBUTTONDOWN, x, y, MK_LBUTTON | modifier);
            send(WM_LBUTTONUP, x, y, modifier);
        };
        clickFile((int)(expanded.x + off.x + 18), (int)(expanded.y + d.P(44) + off.y + 18));
        VERIFY(d.boxSelection_.size() == 1 && d.fileBox_ == 0 && GetFocus() == d.menuOwner_);
        SendMessageW(d.menuOwner_, WM_KEYDOWN, VK_F2, 0);
        name(L"保留的位置");
        VERIFY(fs::is_directory(keep) && g_cfg.boxes[0].items[0] == keep && d.boxAnchor_ == keep);
        VERIFY(desktop::Rename(d.menuOwner_, keep, L"同类新文件") == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
        VERIFY(fs::is_directory(keep) && fs::is_directory(home / L"同类新文件"));
        d.ClosePopup();
        d.SetNative(true);
        send(WM_RBUTTONUP, (int)(box->x + preview.x + 10), (int)(box->y + preview.y + 10));
        name(L"原生模式取消", true);
        VERIFY(!d.menuOwner_ && d.boxOwner_ && fs::exists(keep) && !fs::exists(home / L"原生模式取消"));
        send(WM_RBUTTONUP, (int)(box->x + preview.x + 10), (int)(box->y + preview.y + 10));
        name(L"原生模式盒内改名");
        VERIFY(fs::is_directory(home / L"原生模式盒内改名"));
        d.SetNative(false);
        send(WM_RBUTTONUP, (int)(box->x + preview.x + 10), (int)(box->y + preview.y + 10));
        name(L"保留的位置");
        VERIFY(fs::is_directory(keep) && g_cfg.boxes[0].items[0] == keep && g_cfg.places == places);
        puts("file menu OK: preview, expanded F2, conflict, Esc, real folder rename in both modes with stable index");
        auto linkfile = home / L"测试链接.lnk";
        winrt::com_ptr<IShellLinkW> link;
        VERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))));
        VERIFY(SUCCEEDED(link->SetPath(source.c_str())));
        VERIFY(SUCCEEDED(link.as<IPersistFile>()->Save(linkfile.c_str(), TRUE)));
        d.RefreshItems(); d.MoveItems({ linkfile.wstring() }, 0);
        choice = 10; d.BoxFileMenu(0, linkfile.wstring(), { 45,65 });
        name(L"新链接名");
        VERIFY(fs::exists(home / L"新链接名.lnk") && !fs::exists(linkfile) && fs::exists(source));
        d.ReturnFile((home / L"新链接名.lnk").wstring(), 0);
        VERIFY(g_cfg.boxes[0].items.size() == 2);
        puts("file menu OK: shortcut rename preserves .lnk and leaves target alone");
        testingRecycle = true;
        d.onNotify = [](const wchar_t*, const wstring&, uint32_t) {};
        choice = 6;
        auto thumb = box->cells.at(0).v.Offset();
        auto rightThumb = [&]() {
            send(WM_RBUTTONUP, (int)(box->x + thumb.x + 8), (int)(box->y + thumb.y + 8));
        };
        auto originals = g_cfg.boxes[0].items;
        rightThumb();
        VERIFY(prompts == 1 && !commits && question.find(keep) != wstring::npos && fs::exists(keep));
        VERIFY(originals == g_cfg.boxes[0].items && d.Shown(0).size() == 1);
        allowRecycle = true;
        refuseRecycle = true;
        rightThumb();
        VERIFY(prompts == 2 && !commits && d.Shown(0).size() == 1 && fs::exists(keep));
        refuseRecycle = false;
        d.Open(*box);
        auto& popup = d.cards_.back();
        VERIFY(popup.popup && popup.grid);
        auto inside = popup.cells.at(0).v.Offset();
        send(WM_RBUTTONUP, (int)(popup.x + inside.x + 16), (int)(popup.y + d.P(44) + inside.y + 12));
        VERIFY(prompts == 3 && commits == 1 && !fs::exists(keep) && d.Shown(0).empty());
        VERIFY(originals == g_cfg.boxes[0].items && g_cfg.places == places);
        d.ClosePopup();
        fs::rename(root / L"bin-保留的位置", keep);
        d.RefreshItems();
        VERIFY(d.Shown(0) == vector<wstring>{keep});
        puts("recycle OK: thumbnail, expanded box, cancel, denial, refresh and restore in original slot");
        auto shortcut = home / L"临时快捷方式.url";
        { std::ofstream f(shortcut); f << "[InternetShortcut]\r\nURL=about:blank\r\n"; }
        d.RefreshItems(); d.MoveItems({shortcut.wstring()}, 0);
        choice = 8;
        d.BoxFileMenu(0, shortcut.wstring(), { 40,60 });
        VERIFY(prompts == 4 && commits == 2 && !fs::exists(shortcut) && question.find(L"快捷方式") != wstring::npos);
        VERIFY(d.Shown(0) == vector<wstring>{keep});
        choice = 7;
        d.MoveItems({source.wstring()}, 0);
        d.BoxFileMenu(0, source.wstring(), { 40,60 });
        VERIFY(fs::exists(source) && d.Shown(0) == vector<wstring>{keep});
        VERIFY(desktop::Recycle(h, { source.wstring() }) == desktop::RecycleResult::Failed && prompts == 4);
        puts("recycle OK: shortcut only; external references removed without touching originals");
        d.selected_ = { (home / extra.filename()).wstring(), (home / source.filename()).wstring() };
        VERIFY(d.Selected().size() == 2);
        allowRecycle = false;
        d.SurfaceKey(VK_DELETE);
        VERIFY(prompts == 5 && commits == 2 && d.Selected().size() == 2);
        allowRecycle = true;
        d.SurfaceKey(VK_DELETE);
        VERIFY(prompts == 6 && commits == 3 && d.Selected().empty());
        VERIFY(!fs::exists(home / extra.filename()) && !fs::exists(home / source.filename()) && fs::exists(extra) && fs::exists(source));
        VERIFY(g_cfg.places == places && g_cfg.boxes[0].items[0] == keep);
        puts("recycle OK: multi-selection Delete, cancel/confirm, exact paths and flags, isolated destination");
        allowRecycle = false; choice = 9;
        auto tile = d.tiles_.front();
        POINT point = Center(tile.rc);
        send(WM_RBUTTONUP, point.x, point.y);
        VERIFY(prompts == 7 && commits == 3 && fs::exists(tile.path) && question.find(tile.path) != wstring::npos);
        choice = 6;
        d.Resize(100, Desk::M);
        box = d.At(100);
        VERIFY(box && box->grid && !box->cells.empty());
        auto regular = box->cells.front().v.Offset();
        send(WM_RBUTTONUP, (int)(box->x + regular.x + 16), (int)(box->y + d.P(44) + regular.y + 12));
        VERIFY(prompts == 8 && commits == 3 && fs::exists(keep) && question.find(keep) != wstring::npos);
        puts("recycle OK: right-click on loose tile via native menu and on regular box icon");
        testingRecycle = false;
        choice = 11;
        send(WM_RBUTTONUP, (int)(box->x + regular.x + 16), (int)(box->y + d.P(44) + regular.y + 12));
        name(L"普通盒子里的文件夹");
        VERIFY(fs::is_directory(home / L"普通盒子里的文件夹") && g_cfg.boxes[0].items[0] == (home / L"普通盒子里的文件夹").wstring());
        auto txt = (home / L"新记录 2.txt").wstring();
        d.MoveItems({txt}, 0);
        auto secondItem = box->cells.at(1).v.Offset();
        clickFile((int)(box->x + secondItem.x + 18), (int)(box->y + d.P(44) + secondItem.y + 18), MK_CONTROL);
        VERIFY(d.boxSelection_.size() == 2 && d.boxSelection_.contains(txt));
        clickFile((int)(box->x + secondItem.x + 18), (int)(box->y + d.P(44) + secondItem.y + 18));
        VERIFY(d.boxSelection_.size() == 1 && d.boxAnchor_ == txt);
        SendMessageW(d.menuOwner_, WM_KEYDOWN, VK_F2, 0);
        HWND editor = findEdit();
        VERIFY(editor && LOWORD(SendMessageW(editor, EM_GETSEL, 0, 0)) == 0);
        VERIFY(HIWORD(SendMessageW(editor, EM_GETSEL, 0, 0)) == wcslen(L"新记录 2"));
        name(L"盒内文件.txt");
        VERIFY(fs::exists(home / L"盒内文件.txt") && !fs::exists(txt));
        Config saved2; saved2.path = g_cfg.path;
        VERIFY(saved2.Load() && saved2.boxes[0].items == g_cfg.boxes[0].items);
        puts("file menu OK: regular box right-click, Ctrl selection, F2, stem selection and reload");
        auto oldItems = g_cfg.boxes[0].items;
        clickFile((int)(box->x + regular.x + 16), (int)(box->y + d.P(44) + regular.y + 12), MK_CONTROL);
        VERIFY(d.boxSelection_.size() == 2);
        SendMessageW(d.menuOwner_, WM_KEYDOWN, VK_F2, 0);
        name(L"分组");
        VERIFY(batchPrompts == 1 && oldItems == g_cfg.boxes[0].items && fs::exists(home / L"盒内文件.txt"));
        approveBatch = true;
        desktop::Activate(d.menuOwner_);
        SendMessageW(d.menuOwner_, WM_KEYDOWN, VK_F2, 0);
        name(L"分组");
        VERIFY(batchPrompts == 2 && fs::is_directory(home / L"分组 (1)") && fs::exists(home / L"分组 (2).txt"));
        // 上面的外部改名和回收测试各留一个离线位置。按原路径构造期望值，逐项核对整盒。
        auto expected = oldItems;
        for (auto& item : expected) {
            if (item == (home / L"普通盒子里的文件夹").wstring()) item = (home / L"分组 (1)").wstring();
            else if (item == (home / L"盒内文件.txt").wstring()) item = (home / L"分组 (2).txt").wstring();
        }
        VERIFY(expected.size() == 4 && g_cfg.boxes[0].items == expected);
        Config batch; batch.path = g_cfg.path;
        VERIFY(batch.Load() && batch.boxes[0].items == expected);
        puts("file menu OK: batch F2, cancel/confirm, numbering, suffix, original order and offline slot");
        auto importPath = root / L"盒子粘贴.txt";
        { std::ofstream out(importPath); out << "paste-in-box"; }
        auto pasted = desktop::Selection({importPath.wstring()});
        VERIFY(pasted && SUCCEEDED(pasted->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(testData.put()))));
        d.PasteAt({300,260}, 0); Pump(250); d.RefreshItems();
        VERIFY(fs::exists(importPath) && fs::exists(home / importPath.filename()));
        VERIFY(g_cfg.boxes[0].items.back() == (home / importPath.filename()).wstring());
        testData = nullptr;
        puts("file menu OK: simulated clipboard copied test file directly to selected box");
        TestMarquee(d);
    }
    static void TestMarquee(Desk& d) {
        auto send = [&](UINT m, POINT p, WPARAM flags = 0) {
            SendMessageW(d.input_, m, flags, MAKELPARAM(p.x, p.y));
        };
        auto drag = [&](POINT from, POINT to, WPARAM keys = 0) {
            send(WM_LBUTTONDOWN, from, MK_LBUTTON | keys);
            VERIFY(d.selecting_ && GetCapture() == d.input_);
            send(WM_MOUSEMOVE, to, MK_LBUTTON | keys);
            VERIFY(d.marquee_ && d.marquee_.Parent() == d.top_);
            send(WM_LBUTTONUP, to, keys);
            VERIFY(!d.selecting_ && !d.marquee_ && !GetCapture());
        };
        auto key = [&](WPARAM vk) {
            HWND owner = d.FileOwner();
            desktop::Activate(owner);
            SendMessageW(owner, WM_KEYDOWN, vk, 0);
        };
        auto id = d.NewBox(L"第二个盒子", 0, 2);
        vector<wstring> rows;
        for (int i = 0; i < 15; ++i) {
            auto f = home / (L"框选" + std::to_wstring(i) + L".txt");
            { std::ofstream out(f); out << "marquee"; }
            rows.push_back(f.wstring());
        }
        d.RefreshItems();
        d.MoveItems({rows.begin(), rows.begin() + 12}, 0);
        d.MoveItems({rows.begin() + 12, rows.end()}, id);
        vector<wstring> rest;
        for (auto& t : d.tiles_) rest.push_back(t.path);
        d.MoveItems(rest, 0);
        auto* a = d.At(100);
        auto* b = d.At(100 + id);
        VERIFY(a && a->grid && b && !b->grid && a->maxScroll > 0 && d.tiles_.empty());
        auto before = g_cfg.places;
        auto firstBox = g_cfg.boxes[0].items, secondBox = g_cfg.boxes[1].items;
        auto view = d.BoxViewport(*a);
        auto preview = d.BoxViewport(*b);
        auto cell = [&](Desk::Card& box, int index) { return Center(d.VisibleCell(box, box.cells.at(index))); };
        auto one = cell(*a,0), two = cell(*a,1), thumb = cell(*b,0);
        POINT start{view.right + 100, preview.bottom + 15};
        POINT finish{view.left - 12, view.top - 2};
        drag(start, finish);
        int per = d.ShelfOf(*a).n;
        VERIFY(d.Selected().size() == (size_t)(2 * per + 3) && d.fileBox_ == -1);
        for (size_t i = 0; i < a->cells.size(); ++i)
            VERIFY(a->cells[i].marked == (i < (size_t)per * 2));
        VERIFY(b->cells[0].mark && b->cells[0].mark.IsVisible());
        auto all = d.Selected();
        d.RefreshItems();
        VERIFY(d.Selected() == all);
        key(VK_F2); Pump();
        auto editor = FindWindowW(L"Edit", nullptr);
        VERIFY(editor && GetWindow(editor, GW_OWNER) == d.menuOwner_);
        SendMessageW(editor, WM_KEYDOWN, VK_ESCAPE, 0); Pump();
        VERIFY(d.Selected() == all && d.fileBox_ == -1);
        testingRecycle = true; allowRecycle = false; choice = 9;
        auto oldPrompts = prompts;
        send(WM_RBUTTONUP, thumb);
        VERIFY(prompts == oldPrompts + 1 && d.Selected() == all);
        VERIFY(question.find(std::to_wstring(all.size()) + L" 个项目") != wstring::npos);
        key(VK_DELETE);
        VERIFY(prompts == oldPrompts + 2 && d.Selected() == all);
        send(WM_LBUTTONDOWN, start, MK_LBUTTON);
        send(WM_MOUSEMOVE, finish, MK_LBUTTON);
        send(WM_MOUSEMOVE, {start.x - 10, start.y - 10}, MK_LBUTTON);
        VERIFY(d.Selected().empty() && !b->cells[0].mark.IsVisible());
        key(VK_ESCAPE);
        VERIFY(!d.selecting_ && !d.marquee_ && d.Selected() == all);
        key(VK_ESCAPE);
        VERIFY(d.Selected().empty());
        puts("marquee OK: all files boxed, top overlay, cross-box selection, preview, refresh, right-click, Delete cancel, shrink and Esc");
        POINT inner{view.left + (LONG)d.P(11), one.y};
        drag(inner, {two.x, thumb.y});
        VERIFY(d.fileBox_ == 0 && d.Selected().size() == 4 && !d.boxSelection_.contains(rows.back()));
        drag(inner, two);
        VERIFY(d.Selected().size() == 2 && d.boxSelection_.contains(a->cells[0].path) && d.boxSelection_.contains(a->cells[1].path));
        drag(inner, one, MK_CONTROL);
        VERIFY(d.Selected().size() == 1 && d.boxSelection_.contains(a->cells[1].path));
        drag(inner, one, MK_SHIFT);
        VERIFY(d.Selected().size() == 2);
        send(WM_LBUTTONDOWN,start,MK_LBUTTON);
        send(WM_MOUSEMOVE,finish,MK_LBUTTON);
        send(WM_CANCELMODE,{});
        VERIFY(!d.selecting_ && !d.marquee_ && d.Selected().size() == 2);
        d.Scroll(*a, d.ShelfOf(*a).rh);
        drag({start.x, view.bottom}, finish);
        VERIFY(d.Selected().size() == (size_t)(2 * per) && d.fileBox_ == 0);
        for (int i = 0; i < (int)a->cells.size(); ++i)
            VERIFY(a->cells[i].marked == (i >= per && i < 3*per));
        d.Scroll(*a,0);
        VERIFY(g_cfg.places == before && g_cfg.boxes[0].items == firstBox && g_cfg.boxes[1].items == secondBox);
        puts("marquee OK: grid whitespace, Ctrl, Shift, cancellation, scroll clipping, no group or layout changes");
        d.SetNative(true);
        VERIFY(!d.menuOwner_ && d.Selected().empty());
        d.Open(*b);
        auto& pop = d.cards_.back();
        VERIFY(pop.popup && pop.grid);
        auto popView = d.BoxViewport(pop);
        drag({popView.right - 10, popView.bottom - 12}, cell(pop,0));
        VERIFY(d.fileBox_ == id && d.Selected().size() == 3);
        key(VK_ESCAPE);
        VERIFY(!d.cards_.back().popup && d.Selected().empty());
        d.SetNative(false);
        auto outside = home / L"同时选中.txt";
        { std::ofstream out(outside); out << "loose"; }
        d.RefreshItems();
        VERIFY(d.tiles_.size() == 1);
        drag({1500,900},{0,0});
        VERIFY(d.selected_.contains(outside.wstring()) && d.Selected().size() == all.size()+1);
        auto selected = d.Selected();
        send(WM_RBUTTONUP, one);
        VERIFY(d.Selected() == selected && question.find(outside.wstring()) != wstring::npos);
        send(WM_RBUTTONUP, Center(d.tiles_[0].rc));
        VERIFY(d.Selected() == selected);
        key(VK_ESCAPE);
        VERIFY(d.Selected().empty());
        VERIFY(g_cfg.places == before && g_cfg.boxes[0].items == firstBox && g_cfg.boxes[1].items == secondBox);
        puts("marquee OK: native expanded box, loose + boxed menu, stable selections");
        drag(inner, two);
        auto pair = d.Selected();
        VERIFY(pair.size() == 2);
        send(WM_LBUTTONDOWN, one, MK_LBUTTON);
        send(WM_MOUSEMOVE, thumb, MK_LBUTTON);
        VERIFY(d.lift_.on);
        send(WM_LBUTTONUP, thumb);
        secondBox.insert(secondBox.end(), pair.begin(), pair.end());
        std::erase_if(firstBox, [&](auto& path) { return path == pair[0] || path == pair[1]; });
        VERIFY(!d.lift_.on && g_cfg.places == before && g_cfg.boxes[0].items == firstBox && g_cfg.boxes[1].items == secondBox);
        VERIFY(fs::exists(pair[0]) && fs::exists(pair[1]) && d.Selected().empty());
        puts("marquee OK: explicit group drag, stable ordering of all other entries, no disk moves");
    }
};
int wmain(int argc, wchar_t** argv) {
    if (argc > 1) return argc > 2 && !wcscmp(argv[1], L"--icons") ? iconhelper::Serve(_wtoi(argv[2])) : 0;
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    auto tag = L"QiDockDesktopTest" + std::to_wstring(GetCurrentProcessId());
    auto isolated = CreateDesktopW(tag.c_str(), nullptr, nullptr, 0, DESKTOP_CREATEWINDOW | DESKTOP_CREATEMENU |
        DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS | DESKTOP_ENUMERATE, nullptr);
    VERIFY(isolated && SetThreadDesktop(isolated) && !FindWindowW(L"Progman", nullptr) && !deskicons::List());
    VERIFY(SUCCEEDED(OleInitialize(nullptr)));
    root = fs::current_path() / (tag + L"-" + std::to_wstring(GetTickCount64()));
    home = root / "Desktop"; shared = root / "Public";
    VERIFY(fs::create_directory(root) && fs::create_directory(home) && fs::create_directory(shared));
    try {
        g_gfx.Init(); g_gfx.animate = false;
        DesktopFixture::Run();
    } catch (const winrt::hresult_error& e) { fprintf(stderr, "WinRT error %08x\n", (unsigned)e.code()); return 3; }
    for (auto& entry : fs::directory_iterator(home)) VERIFY(fs::remove(entry.path()));
    VERIFY(fs::remove(home) && fs::remove(shared));
    for (auto& entry : fs::directory_iterator(root)) { VERIFY(entry.is_regular_file()); VERIFY(fs::remove(entry.path())); }
    VERIFY(fs::remove(root));
    puts("all desktop integration tests passed");
}
