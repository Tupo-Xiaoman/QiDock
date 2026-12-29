// 栖 Dock：主程序。平时睡着，只在系统通知“窗口变了 / 屏幕变了”时醒来。
#include "dock.h"
#include "dock_order.h"
#include "island.h"
#include "studio.h"
#include "tray.h"
#include "widgets.h"
#include "desktop.h"
#include "panels.h"
#include <dwmapi.h>
#include <iterator>
#include <ole2.h>
#include <shellapi.h>
#include <shellscalingapi.h>

bool g_test = false;
static const wchar_t* kClass = L"QiDockMain";
// 先按默认布局匹配运行窗口，再应用用户的显示顺序。
static constexpr Item::Kind kDockLeading[] = { Item::Start, Item::Search };
static constexpr int kFirstPin = (int)std::size(kDockLeading);
enum { WM_REBUILD = WM_APP + 1, WM_POKE, WM_VOLUME, WM_MEDIA, WM_NOTRAY, WM_STUDIO, WM_STUDIO_OFF, WM_SAVE_FAILED,
    WM_PAUSE_UI, WM_RESUME_UI, WM_RESUME_ICON,
    T_REFRESH = 1, T_SNAPSHOT, T_DISPLAY, T_RESTORE, T_CLOCK, T_HELLO, T_PAUSE };
static const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

// 模拟按下 Win 或 Win+某键，用来打开系统自带的开始菜单、搜索、通知、快捷设置
void WinKey(WORD key) {
    INPUT in[4]{};
    WORD k[] = { VK_LWIN, key, key, VK_LWIN };
    int n = 0;
    for (int i = 0; i < 4; i++) if (k[i]) {
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = k[i];
        in[n++].ki.dwFlags = i >= 2 ? KEYEVENTF_KEYUP : 0;
    }
    SendInput(n, in, sizeof(INPUT));
}

static struct Main : DockEvents {
    HWND hwnd{};
    UINT taskbarCreated = 0;
    vector<Item> items;
    vector<wstring> undoOrder;
    vector<HWND> wins;                       // 从前到后
    struct WindowApp { DWORD pid; AppInfo app; };
    std::map<HWND, WindowApp> known;
    std::map<wstring, wstring> names;
    vector<std::unique_ptr<DockView>> views;
    std::unique_ptr<Island> island;
    std::unique_ptr<Desk> desk;
    std::unique_ptr<Tray> tray;
    std::unique_ptr<Studio> studio;
    std::unique_ptr<Panels> panels;
    bool paused = false;
    logic::FocusSession savedFocus;
    float lastVol = -1; bool lastMute = false; wstring hello; bool power = false;
    vector<MonitorInfo> monitors;
    wstring scene;
    HWINEVENTHOOK locHook{};
    DWORD locPid = 0;
    int ac = -1;
    HWND lastFg{};
    bool saveWarning = false;

    void Later(UINT id, int ms) { SetTimer(hwnd, id, ms, nullptr); }

    Look MakeLook() {
        Look l;
        DWORD v = 1, n = sizeof v;
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &n);
        l.dark = v == 0;
        DWORD tr = 1; n = sizeof tr;
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &tr, &n);
        SYSTEM_POWER_STATUS p{};
        if (GetSystemPowerStatus(&p)) {
            l.battery = p.ACLineStatus == 0;
            if (ac < 0 && p.ACLineStatus != 255) ac = p.ACLineStatus;
        }
        l.solid = !tr;
        BOOL an = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &an, 0);
        l.animate = g_gfx.animate = an;
        return l;
    }

    void BuildItems() {
        wins = AppWindows();
        HWND fg = GetForegroundWindow();
        std::map<HWND, WindowApp> k2;
        items.clear();
        for (auto kind : kDockLeading) items.emplace_back().kind = kind;
        for (auto& p : g_cfg.pins) { Item i; i.app = p; i.pinned = true; items.push_back(i); }
        size_t pinnedEnd = items.size();
        vector<Item> loose;
        for (HWND h : wins) {
            DWORD pid = 0;
            if (!GetWindowThreadProcessId(h, &pid)) continue;
            auto f = known.find(h);
            AppInfo a = f != known.end() && f->second.pid == pid ? f->second.app : AppOfWindow(h);
            if (a.key.empty()) continue;
            k2[h] = { pid, a };
            Item* t = nullptr;
            for (size_t i = kFirstPin; i < pinnedEnd && !t; i++) if (logic::SameApp(items[i].app.key, a.key)) t = &items[i];
            for (auto& i : loose) if (!t && i.app.key == a.key) t = &i;
            if (!t) {
                auto& nm = names[a.key];
                if (nm.empty()) nm = AppName(a);
                a.name = nm;
                Item i; i.app = a;
                loose.push_back(i);
                t = &loose.back();
            }
            t->wins.push_back(h);
            if (h == fg) t->active = true;
        }
        known = std::move(k2);
        // 没固定的软件按打开顺序排，切换窗口时不会跳来跳去
        static vector<wstring> order;
        for (auto i = loose.rbegin(); i != loose.rend(); ++i)
            if (std::find(order.begin(), order.end(), i->app.key) == order.end()) order.push_back(i->app.key);
        std::erase_if(order, [&](auto& k) { return std::none_of(loose.begin(), loose.end(), [&](Item& i) { return i.app.key == k; }); });
        std::sort(loose.begin(), loose.end(), [&](const Item& a, const Item& b) {
            return std::find(order.begin(), order.end(), a.app.key) < std::find(order.begin(), order.end(), b.app.key);
        });
        for (auto& i : loose) items.push_back(i);
        Item sp; sp.kind = Item::Sep; items.push_back(sp);
        Item sd; sd.kind = Item::Studio; sd.active = studio && fg == studio->Window(); items.push_back(sd);
        Item ty; ty.kind = Item::Tray; items.push_back(ty);
        SYSTEMTIME d;
        GetLocalTime(&d);
        Item ca; ca.kind = Item::Calendar; ca.app.name = std::to_wstring(d.wDay); items.push_back(ca);   // 名字带日期，过了零点就换新图标
        Item tr; tr.kind = Item::Trash; items.push_back(tr);
        dockorder::Apply(items, g_cfg.dockOrder);
    }

    void Refresh() {
        taskbar::HideAgain();             // 启动时系统会晚一拍又把任务栏显示出来，这里顺手复查
        BuildItems();
        if (studio && !IsIconic(studio->Window())) wins.insert(wins.begin(), studio->Window());      // 自己的窗口也要让 Dock 看得见、躲得开
        for (auto& v : views) { v->Sync(items); v->Evaluate(wins); }
        if (island) island->Evaluate(wins);
        if (desk) desk->Evaluate(wins);
        EvalTray();
        WatchForeground();
        Later(T_SNAPSHOT, 1500);
    }

    void EvalTray() {
        LONG right = LONG_MIN;
        for (auto& v : views) if (v->IsMain()) right = v->Right();
        if (tray) tray->Evaluate(wins, right);
    }
    void WatchForeground() {          // 只盯前台软件的窗口移动，其他软件怎么动都不用醒
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid == locPid) return;
        if (locHook) UnhookWinEvent(locHook);
        locPid = pid;
        locHook = pid && pid != GetCurrentProcessId() ? SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnEvent, pid, 0,
            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS) : nullptr;
    }

    static wstring KeyOf(const vector<MonitorInfo>& m) {
        return logic::SceneKey(vector<logic::Screen>(m.begin(), m.end()));
    }

    static bool Modified() {
        for (int key : { VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN })
            if (GetAsyncKeyState(key) < 0) return true;
        return false;
    }
    static void Original(PanelKind kind) {
        if (Modified()) return;   // 不合成 Win+Shift+S 等组合键
        switch (kind) {
        case PanelKind::Start: WinKey(0); break;
        case PanelKind::Search: WinKey('S'); break;
        case PanelKind::Quick: WinKey('A'); break;
        case PanelKind::Calendar: WinKey('N'); break;
        }
    }
    void Panel(PanelKind kind, POINT at, bool original = false) {
        if (paused || Modified()) return;
        HIGHCONTRASTW hc{ sizeof hc };
        bool contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
        if (g_cfg.style.customPanels && !original && !contrast) {
            auto mon = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST);
            for (auto& m : monitors) if (m.handle == mon) {
                if (!panels) panels = std::make_unique<Panels>(Original, Launch);
                vector<AppInfo> files;
                if (desk && (kind == PanelKind::Search || kind == PanelKind::Start)) files = desk->SearchItems();
                if (panels->Toggle(kind, at, m, MakeLook(), files)) return;
                break;
            }
        }
        if (panels) panels->Dismiss();
        Original(kind);
    }
    void BuildViews(int holdMs) {
        if (panels) panels->Dismiss();
        auto next = QueryMonitors();
        if (next.empty()) { Later(T_DISPLAY, 1000); return; }
        monitors = std::move(next);
        scene = KeyOf(monitors);
        int main = logic::PickDockScreen(vector<logic::Screen>(monitors.begin(), monitors.end()), g_cfg.homes);
        if (studio) studio->DeskGone();
        auto previousFocus = desk ? desk->FocusState() : savedFocus;
        savedFocus = {};
        views.clear();
        island.reset();
        desk.reset();
        tray.reset();
        BuildItems();
        Look look = MakeLook();
        for (int i = 0; i < (int)monitors.size(); i++) {
            auto v = std::make_unique<DockView>(monitors[i], i == main, look, this);
            v->Sync(items);
            if (i == main) v->Hold(holdMs);            // 先亮个相，再按需躲开
            v->Evaluate(wins);
            views.push_back(std::move(v));
        }
        if (g_cfg.style.island) island = std::make_unique<Island>(monitors[main], look);
        if (island) island->onAction = [this](int a) {
            POINT p{}; GetCursorPos(&p);
            p.y += (LONG)(24 * GetDpiForSystem() / 96);
            if (a == 1 || a == 2) Panel(a == 1 ? PanelKind::Quick : PanelKind::Calendar, p);
            else taskbar::ToggleTray(p, true, hwnd, WM_NOTRAY);
        };
        if (island) island->Evaluate(wins);
        if (g_cfg.desk) {
            auto& m = monitors[main];
            desk = std::make_unique<Desk>(m, look, (m.rc.bottom - m.rc.top) - 90.f * m.dpi / 96 * g_cfg.size / 50);
            desk->onNotify = [this](const wchar_t* g, const wstring& t, uint32_t c) { if (island) island->Notify(g, t, -1, c, 5000); };
            desk->onStudio = [this] { PostMessageW(hwnd, WM_STUDIO, 0, 0); };
            desk->onChanged = [this] { if (studio) studio->Refresh(); };
            desk->RestoreFocus(previousFocus);
            desk->Evaluate(wins);
        } else deskicons::Show();
        if (g_cfg.style.tray) {
            tray = std::make_unique<Tray>(monitors[main], look);
            tray->onAction = [this](int a, POINT p) {
                if (a == Tray::Quick) Panel(PanelKind::Quick, p);
                else if (a == Tray::Notify) Panel(PanelKind::Calendar, p);
                else if (a == Tray::More) taskbar::ToggleTray(p, false, hwnd, WM_NOTRAY);
                else PostMessageW(hwnd, WM_REBUILD, 0, 0);
            };
            EvalTray();
        }
        if (studio) studio->Refresh();
        WatchForeground();
    }
    void OpenStudio() {
        if (panels) panels->Dismiss();
        if (studio) { ShowWindow(studio->Window(), SW_RESTORE); SetForegroundWindow(studio->Window()); return; }
        StudioHost h;
        h.desk = [this] { return desk.get(); };
        h.rebuild = [this] { PostMessageW(hwnd, WM_REBUILD, 0, 0); };
        h.autostart = [this] { return Autostart(); };
        h.flipAutostart = [this] { ToggleAutostart(); };
        h.quit = [this] { PostMessageW(hwnd, WM_CLOSE, 0, 0); };
        h.moved = [this] { Later(T_REFRESH, 60); };
        int main = logic::PickDockScreen(vector<logic::Screen>(monitors.begin(), monitors.end()), g_cfg.homes);
        if (main < 0) return;
        studio = std::make_unique<Studio>(h, monitors[main], MakeLook(), hwnd, WM_STUDIO_OFF);
        Later(T_REFRESH, 60);
    }
    void ClockTimer() {                  // 对准下一个整分钟，一分钟只醒一次
        SYSTEMTIME t;
        GetLocalTime(&t);
        Later(T_CLOCK, (60 - t.wSecond) * 1000 - t.wMilliseconds + 30);
    }

    static void CALLBACK OnEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD);

    void OnClick(int i, bool forceNew, POINT above) override {
        if (i < 0 || i >= (int)items.size()) return;
        Item it = items[i];
        if (it.kind == Item::Start) { Panel(PanelKind::Start, above, forceNew); return; }
        if (it.kind == Item::Search) { Panel(PanelKind::Search, above, forceNew); return; }
        if (it.kind == Item::Calendar) { Panel(PanelKind::Calendar, above, forceNew); return; }
        if (it.kind == Item::Studio) { if (studio && GetForegroundWindow() == studio->Window()) ShowWindow(studio->Window(), SW_MINIMIZE); else OpenStudio(); return; }
        if (it.kind == Item::Tray) { taskbar::ToggleTray(above, false, hwnd, WM_NOTRAY); return; }
        if (it.kind == Item::Trash) {
            AppInfo a; a.exe = L"explorer.exe"; a.args = L"shell:RecycleBinFolder";
            Launch(a);
            return;
        }
        if (it.wins.empty() || forceNew) {
            for (auto& v : views) v->Bounce(it.app.key);
            Launch(it.app);
            return;
        }
        HWND fg = GetForegroundWindow();
        auto f = std::find(it.wins.begin(), it.wins.end(), fg);
        if (f == it.wins.end()) ActivateWindow(it.wins[0]);
        else if (it.wins.size() == 1) ShowWindowAsync(fg, SW_MINIMIZE);
        else ActivateWindow(it.wins.back());                 // 多个窗口时轮流切换
    }

    void OnPick(HWND w, bool close) override {
        if (close) PostMessageW(w, WM_CLOSE, 0, 0); else ActivateWindow(w);
    }

    bool SetOrder(vector<wstring> order, bool undo = false) {
        if (order.empty()) return false;
        auto previous = dockorder::Keys(items);
        if (order == previous || !g_cfg.SaveDockOrder(order)) return false;
        if (undo) undoOrder.clear();
        else undoOrder = std::move(previous);
        dockorder::Apply(items, order);
        for (auto& v : views) v->Sync(items);
        return true;
    }
    bool OnReorder(int from, int to) override {
        return SetOrder(dockorder::Moved(items, from, to));
    }

    bool Autostart() { return RegGetValueW(HKEY_CURRENT_USER, kRun, L"QiDock", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }
    void ToggleAutostart() {
        if (Autostart()) { RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, L"QiDock"); return; }
        wchar_t b[1024];
        GetModuleFileNameW(nullptr, b, 1024);
        wstring v = L"\"" + wstring(b) + L"\"";
        RegSetKeyValueW(HKEY_CURRENT_USER, kRun, L"QiDock", REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2);
    }

    void OnMenu(int i, POINT pt, HMONITOR mon) override {
        if (panels) panels->Dismiss();
        enum { NEW = 1, PIN, CLOSE, ALWAYS, HOME, REVEAL, AUTO, QUIT, DESK, STUDIO, SMALL, MID, LARGE, MODE, GLASS, PAUSE_UI,
               STEP_LEFT, STEP_RIGHT, TO_FIRST, TO_LAST, UNDO_MOVE, WIN = 100 };
        Item it;
        bool app = i >= 0 && i < (int)items.size() && items[i].kind == Item::App;
        if (app) it = items[i];
        MonitorInfo mi;
        for (auto& m : monitors) if (m.handle == mon) mi = m;
        bool home = std::find(g_cfg.homes.begin(), g_cfg.homes.end(), mi.id) != g_cfg.homes.end();
        HMENU m = CreatePopupMenu(), sz = CreatePopupMenu();
        // 菜单打开期间可能收到窗口增减通知。执行时按身份重新定位，绝不移动顶替旧下标的图标。
        wstring moveKey = dockorder::Movable(items, i) ? dockorder::Key(items[i]) : L"";
        if (app) {
            for (size_t k = 0; k < it.wins.size() && k < 12; k++) {
                wstring t = WindowTitle(it.wins[k]);
                if (t.size() > 42) t = t.substr(0, 41) + L"…";
                for (size_t p = 0; (p = t.find(L'&', p)) != wstring::npos; p += 2) t.insert(p, 1, L'&');
                AppendMenuW(m, MF_STRING, WIN + k, t.c_str());
            }
            if (!it.wins.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING, NEW, it.wins.empty() ? L"打开" : L"再开一个");
            AppendMenuW(m, MF_STRING | (it.pinned ? MF_CHECKED : 0), PIN, L"固定在 Dock 上");
            if (!it.wins.empty()) AppendMenuW(m, MF_STRING, CLOSE, it.wins.size() > 1 ? L"关闭所有窗口" : L"关闭窗口");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        }
        if (!moveKey.empty() || !undoOrder.empty()) {
            HMENU pos = CreatePopupMenu();
            if (!moveKey.empty()) {
                UINT left = MF_STRING | (i == 0 ? MF_GRAYED : 0);
                UINT right = MF_STRING | (i + 1 == (int)items.size() ? MF_GRAYED : 0);
                AppendMenuW(pos, left, STEP_LEFT, L"向左移一格");
                AppendMenuW(pos, right, STEP_RIGHT, L"向右移一格");
                AppendMenuW(pos, left, TO_FIRST, L"移到最左边");
                AppendMenuW(pos, right, TO_LAST, L"移到最右边");
            }
            if (!undoOrder.empty()) {
                if (!moveKey.empty()) AppendMenuW(pos, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(pos, MF_STRING, UNDO_MOVE, L"撤销上次移动");
            }
            AppendMenuW(m, MF_POPUP, (UINT_PTR)pos, L"调整位置");
        }
        AppendMenuW(sz, MF_STRING | (g_cfg.size == 42 ? MF_CHECKED : 0), SMALL, L"小");
        AppendMenuW(sz, MF_STRING | (g_cfg.size == 50 ? MF_CHECKED : 0), MID, L"中");
        AppendMenuW(sz, MF_STRING | (g_cfg.size == 60 ? MF_CHECKED : 0), LARGE, L"大");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)sz, L"图标大小");
        AppendMenuW(m, MF_STRING | (g_cfg.alwaysShow ? MF_CHECKED : 0), ALWAYS, L"一直显示（不躲开窗口）");
        if (!mi.internal && !mi.isVirtual)
            AppendMenuW(m, MF_STRING | (home ? MF_CHECKED : 0), HOME, (L"接上 " + (mi.name.empty() ? L"这块屏幕" : mi.name) + L" 时，Dock 放在它上面").c_str());
        AppendMenuW(m, MF_STRING | (g_cfg.desk ? MF_CHECKED : 0), DESK, L"桌面卡片");
        if (desk) AppendMenuW(m, MF_STRING, MODE, g_cfg.oldIcons ? L"切换到 QiDock 桌面" : L"切换到 Windows 原生桌面");
        AppendMenuW(m, MF_STRING, STUDIO, L"打开桌面工作台…");
        AppendMenuW(m, MF_STRING | (g_cfg.style.customPanels ? MF_CHECKED : 0), GLASS, L"用 QiDock 简版面板替代 Windows 原生面板");
        AppendMenuW(m, MF_STRING, REVEAL, L"临时显示原任务栏\tCtrl+Alt+B");
        AppendMenuW(m, MF_STRING, PAUSE_UI, L"Computer Use 模式（暂停 QiDock，双击程序恢复）");
        AppendMenuW(m, MF_STRING | (Autostart() ? MF_CHECKED : 0), AUTO, L"开机自动启动");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, QUIT, L"退出并恢复 Windows 任务栏");

        for (auto& v : views) if (v->Monitor().handle == mon) v->SetMenuOpen(true);
        SetForegroundWindow(hwnd);
        int c = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_CENTERALIGN | TPM_BOTTOMALIGN, pt.x, pt.y, hwnd, nullptr);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        DestroyMenu(m);
        for (auto& v : views) if (v->Monitor().handle == mon) v->SetMenuOpen(false);
        Later(T_REFRESH, 60);
        switch (c) {
        case UNDO_MOVE: SetOrder(undoOrder, true); break;
        case STEP_LEFT: case STEP_RIGHT: case TO_FIRST: case TO_LAST: {
            auto found = std::find_if(items.begin(), items.end(), [&](const Item& x) { return dockorder::Key(x) == moveKey; });
            if (found != items.end()) {
                int at = (int)(found - items.begin());
                OnReorder(at, c == TO_FIRST ? 0 : c == TO_LAST ? (int)items.size() - 1 : at + (c == STEP_LEFT ? -1 : 1));
            }
            break;
        }
        case NEW:
            for (auto& v : views) v->Bounce(it.app.key);
            Launch(it.app);
            break;
        case PIN: {
            auto& p = g_cfg.pins;
            if (it.pinned) std::erase_if(p, [&](AppInfo& a) { return a.key == it.app.key; });
            else p.push_back(it.app);
            g_cfg.Save();
            break;
        }
        case CLOSE: for (HWND w : it.wins) PostMessageW(w, WM_CLOSE, 0, 0); break;
        case ALWAYS: g_cfg.alwaysShow = !g_cfg.alwaysShow; g_cfg.Save(); break;
        case HOME:
            if (home) std::erase(g_cfg.homes, mi.id); else g_cfg.homes.push_back(mi.id);
            g_cfg.Save();
            PostMessageW(hwnd, WM_REBUILD, 0, 0);
            break;
        case REVEAL: ToggleReveal(); break;
        case GLASS:
            g_cfg.style.customPanels = !g_cfg.style.customPanels;
            if (!g_cfg.SaveStyle()) g_cfg.style.customPanels = !g_cfg.style.customPanels;
            if (studio) studio->Refresh();
            break;
        case PAUSE_UI: PostMessageW(hwnd, WM_PAUSE_UI, 0, 0); break;
        case DESK: g_cfg.desk = !g_cfg.desk; g_cfg.SaveDesk(); PostMessageW(hwnd, WM_REBUILD, 0, 0); break;
        case STUDIO: OpenStudio(); break;
        case MODE: if (desk) desk->SetNative(!g_cfg.oldIcons); break;
        case AUTO: ToggleAutostart(); break;
        case SMALL: case MID: case LARGE:
            g_cfg.size = c == SMALL ? 42 : c == MID ? 50 : 60;
            g_cfg.Save();
            PostMessageW(hwnd, WM_REBUILD, 0, 0);
            break;
        case QUIT: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
        default: if (c >= WIN && c - WIN < (int)it.wins.size()) ActivateWindow(it.wins[c - WIN]);
        }
    }

    void ToggleReveal() {
        taskbar::Reveal(!taskbar::Revealed());
        for (auto& v : views) v->Evaluate(wins);
        if (island) island->Evaluate(wins);
        EvalTray();
    }

    void ResumeIcon(bool show) {
        NOTIFYICONDATAW n{ sizeof n };
        n.hWnd = hwnd; n.uID = 1;
        n.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
        n.uCallbackMessage = WM_RESUME_ICON;
        n.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy_s(n.szTip, L"QiDock 已暂停，单击恢复");
        Shell_NotifyIconW(show ? NIM_ADD : NIM_DELETE, &n);
    }
    void Pause() {
        if (paused) return;
        paused = true;  // 还原任务栏前先停止响应显示事件
        for (UINT id = T_REFRESH; id <= T_PAUSE; ++id) KillTimer(hwnd, id);
        UnregisterHotKey(hwnd, 1);
        if (locHook) UnhookWinEvent(locHook);
        locHook = nullptr; locPid = 0;
        if (desk) savedFocus = desk->FocusState();
        if (studio) studio->DeskGone();
        panels.reset();
        studio.reset();
        views.clear(); tray.reset(); island.reset(); desk.reset();
        known.clear(); items.clear(); wins.clear(); hello.clear(); power = false;
        deskicons::Show();
        taskbar::Restore(true);
        ResumeIcon(true);
    }
    void Resume() {
        KillTimer(hwnd, T_PAUSE);
        if (!paused) return;
        if (!taskbar::Hide()) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }
        ResumeIcon(false);
        paused = false;
        RegisterHotKey(hwnd, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'B');
        ac = -1;
        BuildViews(2000);
        ClockTimer();
        Later(T_SNAPSHOT, 1500);
    }
} g;

void CALLBACK Main::OnEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD) {
    if (g.paused || obj != OBJID_WINDOW || child != 0 || !h) return;
    if (ev == EVENT_OBJECT_SHOW && taskbar::IsTaskbar(h)) { taskbar::HideAgain(); return; }
    if (ev == EVENT_OBJECT_DESTROY) {
        if (!g.known.erase(h)) return; // 即使同一进程马上复用句柄，也要重新识别应用
    }
    else if (ev == EVENT_OBJECT_HIDE) { if (!g.known.count(h)) return; }
    else if (ev == EVENT_SYSTEM_FOREGROUND) {
        if (h == g.hwnd) return;
        if (taskbar::Revealed()) {            // 离开任务栏去用别的软件时，自动收回
            wchar_t b[1024]{}; DWORD pid = 0, n = 1024;
            GetWindowThreadProcessId(h, &pid);
            if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) { QueryFullProcessImageNameW(p, 0, b, &n); CloseHandle(p); }
            wstring e = logic::Lower(b);
            if (IsAppWindow(h) || (!e.ends_with(L"\\explorer.exe") && e.find(L"\\systemapps\\") == wstring::npos)) taskbar::Reveal(false);
        }
        for (auto& v : g.views) v->Raise();
    }
    else if (GetAncestor(h, GA_ROOT) != h || !(IsAppWindow(h) || g.known.count(h))) return;
    g.Later(T_REFRESH, ev == EVENT_OBJECT_LOCATIONCHANGE ? 160 : 70);
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_RESUME_UI || (m == WM_RESUME_ICON && l == WM_LBUTTONUP) || (g.paused && m == WM_POKE)) {
        g.Resume(); return 0;
    }
    if (g.paused) {
        if (g.taskbarCreated && m == g.taskbarCreated) { g.ResumeIcon(true); return 0; }
        if (m == WM_TIMER) { KillTimer(h, w); return 0; }
        if (m == WM_REBUILD || m == WM_PAUSE_UI || m == WM_HOTKEY || m == WM_NOTRAY || m == WM_STUDIO ||
            m == WM_STUDIO_OFF || m == WM_DISPLAYCHANGE || m == WM_SETTINGCHANGE) return 0;
        if (m == WM_POWERBROADCAST) return TRUE;
    }
    if (g.taskbarCreated && m == g.taskbarCreated) {      // 资源管理器重启了，重新收起它的任务栏
        if (!taskbar::Hide()) { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
        g.Later(T_REFRESH, 500);
        return 0;
    }
    // 弹出菜单和鼠标捕获会运行嵌套消息循环，回调返回前不能销毁正在操作的视图。
    bool pause = m == WM_PAUSE_UI || (m == WM_TIMER && w == T_PAUSE);
    if (pause || m == WM_REBUILD || (m == WM_TIMER && w == T_DISPLAY)) {
        GUITHREADINFO info{ sizeof info };
        if (desktop::Busy() || GetCapture() || (GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & (GUI_INMENUMODE | GUI_INMOVESIZE)))) {
            g.Later(pause ? T_PAUSE : T_DISPLAY, 200);
            return 0;
        }
        if (pause) { g.Pause(); return 0; }
    }
    switch (m) {
    case WM_SAVE_FAILED:
        if (!g.saveWarning) {
            g.saveWarning = true;
            MessageBoxW(h, L"未能保存设置，磁盘上原来的配置已保留。请检查文件是否被占用、改动或设为只读。未保存的调整可能在退出时丢失。", L"栖 Dock", MB_ICONWARNING);
            g.saveWarning = false;
        }
        return 0;
    case WM_TIMER:
        KillTimer(h, w);
        if (w == T_CLOCK && g.panels) g.panels->Refresh(PanelKind::Calendar);
        if (w == T_REFRESH) g.Refresh();
        if (w == T_SNAPSHOT) taskbar::HideAgain();
        if (w == T_SNAPSHOT && Main::KeyOf(QueryMonitors()) == g.scene) SnapshotWindows(g.scene);
        if (w == T_DISPLAY) {
            wstring old = g.scene;
            auto before = g.monitors;
            g.BuildViews(2600);
            taskbar::HideAgain();
            for (auto& a : g.monitors) if (std::none_of(before.begin(), before.end(), [&](auto& b) { return b.id == a.id; }) && !a.internal) g.hello = L"已接上 " + (a.name.empty() ? L"显示器" : a.name);
            for (auto& b : before) if (std::none_of(g.monitors.begin(), g.monitors.end(), [&](auto& a) { return b.id == a.id; }) && !b.internal) g.hello = L"已断开 " + (b.name.empty() ? L"显示器" : b.name);
            if (g.power && g.island) {
                g.power = false;
                SYSTEM_POWER_STATUS p{};
                GetSystemPowerStatus(&p);
                bool on = p.ACLineStatus == 1;
                g.island->Notify(on ? L"\xE945" : L"\xEBA7", (on ? L"已接通电源  " : L"使用电池  ") + std::to_wstring(p.BatteryLifePercent) + L"%", -1, on ? 0xFF5CDC96 : 0xFFFFD166, 2600);
            }
            if (!g.hello.empty()) g.Later(T_HELLO, 700);
            if (g.scene != old) g.Later(T_RESTORE, 900);  // 等系统自己先挪完，再恢复窗口位置
        }
        if (w == T_HELLO && g.island) { g.island->Notify(L"\xE7F4", g.hello, -1, 0xFF7CC4FF, 2600); g.hello.clear(); }
        if (w == T_CLOCK) { if (g.island) g.island->Tick(); if (g.desk) g.desk->Tick(); if (g.tray) g.tray->Minute(); g.ClockTimer(); static int day = 0; SYSTEMTIME d; GetLocalTime(&d); if (d.wDay != day) { if (day) g.Later(T_REFRESH, 50); day = d.wDay; } }
        if (w == T_RESTORE) { RescueWindows(); RestoreWindows(g.scene); g.Later(T_REFRESH, 400); }
        return 0;
    case WM_DISPLAYCHANGE:
        KillTimer(h, T_SNAPSHOT);                          // 屏幕正在变，别把乱掉的位置存下来
        g.Later(T_DISPLAY, 700);
        return 0;
    case WM_SETTINGCHANGE:
        if (w == SPI_SETCLIENTAREAANIMATION || (l && !wcscmp((const wchar_t*)l, L"ImmersiveColorSet"))) g.Later(T_DISPLAY, 500);
        return 0;
    case WM_POWERBROADCAST:
        if (w == PBT_APMPOWERSTATUSCHANGE) {
            SYSTEM_POWER_STATUS p{};
            if (!GetSystemPowerStatus(&p) || p.ACLineStatus == 255) return TRUE;
            static int warned = 0;
            if (g.ac != p.ACLineStatus) {
                g.Later(T_DISPLAY, 500);
                g.hello.clear();
                g.power = true;
            }
            g.ac = p.ACLineStatus;
            if (g.tray) g.tray->Render();
            int pct = p.BatteryLifePercent;
            if (g.ac == 1) warned = 0;
            else if (pct <= 20 && !warned && g.island) { warned = 1; g.island->Notify(L"\xEBA2", L"电量只剩 " + std::to_wstring(pct) + L"%", pct / 100.f, 0xFFFF7A6B, 4000); }
        }
        if (w == PBT_APMRESUMEAUTOMATIC) g.Later(T_DISPLAY, 1500);
        return TRUE;
    case WM_VOLUME: {
        if (w == 1) { g_sound.Rebind(); if (g.desk) g.desk->AudioDeviceChanged(); }
        bool mu; float v = g_sound.Level(&mu);
        bool ch = v != g.lastVol || mu != g.lastMute;
        g.lastVol = v; g.lastMute = mu;
        if (ch && g.island) g.island->VolumeChanged();
        if (ch && g.tray) g.tray->Render();
        if (ch && g.panels) g.panels->Refresh(PanelKind::Quick);
        return 0;
    }
    case WM_MEDIA: if (g.island) g.island->MediaChanged(); if (g.desk) g.desk->MediaChanged(); if (g.panels) g.panels->Refresh(PanelKind::Quick); return 0;
    case WM_HOTKEY: g.ToggleReveal(); return 0;
    case WM_NOTRAY: if (!taskbar::Revealed()) g.ToggleReveal(); return 0;
    case WM_REBUILD: g.BuildViews(1500); return 0;
    case WM_STUDIO: g.OpenStudio(); return 0;
    case WM_STUDIO_OFF: g.studio.reset(); g.Later(T_REFRESH, 30); return 0;
    case WM_POKE: for (auto& v : g.views) if (v->IsMain()) { v->Hold(2500); v->Evaluate(g.wins); } g.OpenStudio(); return 0;
    case WM_ENDSESSION: if (w && !g.paused) { deskicons::Show(); taskbar::Restore(); } return 0;
    case WM_CLOSE: if (g.paused) g.ResumeIcon(false); DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    wstring arg = argc > 1 ? argv[1] : L"";
    if (arg == L"--media") {
        auto event = argc == 3 ? reinterpret_cast<HANDLE>(_wcstoui64(argv[2], nullptr, 10)) : nullptr;
        LocalFree(argv);
        return Sound::ServeMedia(event);
    }
    if (arg == L"--icons" && argc > 2) return iconhelper::Serve(_wtoi(argv[2]));
    if (arg == L"--bright" && argc > 5) return iconhelper::Bright(_wtoi(argv[2]), _wtoi(argv[3]), _wtoi(argv[4]), _wtoi(argv[5]));
    // 自检绝不进入桌面接管流程。参数拼错也不能启动第二套桌面。
    if (arg == L"--test") {
        logic::FocusSession timer;
        timer.Reset(25);
        return timer.StartTask(L"测试", 25, 100) && logic::BoxOf(L"Codex", L".lnk", false) == logic::Ai ? 0 : 1;
    }
    if (arg == L"--guard" && argc > 2) return g_cfg.InitPath() ? taskbar::RunGuard(_wtoi(argv[2])) : 1;
    HWND other = FindWindowW(kClass, nullptr);
    if (arg == L"--pause" || arg == L"--resume") {
        LocalFree(argv);
        return other && PostMessageW(other, arg == L"--pause" ? WM_PAUSE_UI : WM_RESUME_UI, 0, 0) ? 0 : 1;
    }
    if (arg == L"--quit") { if (other) PostMessageW(other, WM_CLOSE, 0, 0); return 0; }
    if (argv) LocalFree(argv);
    if (!arg.empty()) return 2;
    winrt::handle single{ CreateMutexW(nullptr, FALSE, L"QiDockSingleInstance") };
    if (!single) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { if (other) { AllowSetForegroundWindow(ASFW_ANY); PostMessageW(other, WM_POKE, 0, 0); } return 0; }
    if (!g_cfg.Load()) {
        MessageBoxW(nullptr, L"无法完整读取 QiDock.ini，已停止启动以保护你的分组和位置。请检查文件或从备份恢复。", L"栖 Dock", MB_ICONERROR);
        return 1;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    struct OleScope {
        HRESULT hr = OleInitialize(nullptr);
        ~OleScope() { if (SUCCEEDED(hr)) OleUninitialize(); }
    } ole;
    bool ownsDesktop = false;
    try {
        g_gfx.Init();
        if (g_cfg.firstRun) {
            g_cfg.pins = TaskbarPins();
            for (auto& m : QueryMonitors()) if (!m.internal && !m.isVirtual) g_cfg.homes.push_back(m.id);
            if (!g_cfg.Save()) {
                MessageBoxW(nullptr, L"无法保存初始设置。请检查程序目录是否可写。", L"栖 Dock", MB_ICONERROR);
                return 1;
            }
        }
        // 右键菜单跟着系统的深浅色走（系统组件里没有公开的入口，取不到就算了）
        if (HMODULE ux = LoadLibraryW(L"uxtheme.dll")) if (auto f = (int(WINAPI*)(int))GetProcAddress(ux, MAKEINTRESOURCEA(135))) f(1);
        WNDCLASSW wc{};
        wc.hInstance = inst;
        wc.lpfnWndProc = MainProc;
        wc.lpszClassName = kClass;
        RegisterClassW(&wc);
        g.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"QiDock", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
        if (!g.hwnd || !taskbar::StartGuard(g.hwnd) || !taskbar::Hide()) {
            if (!g_test) MessageBoxW(nullptr, L"无法启动恢复进程或保存原任务栏状态。请检查程序目录是否可写。", L"栖 Dock", MB_ICONERROR);
            return 1;
        }
        ownsDesktop = true;
        g_cfg.saveError = [] { PostMessageW(g.hwnd, WM_SAVE_FAILED, 0, 0); };
        g.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        RegisterHotKey(g.hwnd, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'B');
        g_sound.Init(g.hwnd, WM_VOLUME, WM_MEDIA);
        g.lastVol = g_sound.Level(&g.lastMute);
        g.BuildViews(4000);
        g.ClockTimer();
        const DWORD fl = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
        for (auto [a, b] : { std::pair{ EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND }, { EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND },
                 { EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND }, { EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE },
                 { EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED } })
            SetWinEventHook(a, b, nullptr, Main::OnEvent, 0, 0, fl);
        g.Later(T_SNAPSHOT, 1500);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); g_gfx.Commit(); }
        g.taskbarCreated = 0;
        g.panels.reset();
        if (!g.paused) deskicons::Show();
        taskbar::Restore();
        ownsDesktop = false;
        g.studio.reset();
        g.tray.reset();
        g.desk.reset();
        g.island.reset();
        g.views.clear();
        g_sound.Close();
    } catch (winrt::hresult_error const& e) {
        if (ownsDesktop) { deskicons::Show(); taskbar::Restore(); }
        g_sound.Close();
        wchar_t b[32];
        swprintf_s(b, L" (0x%08X)", (unsigned)e.code());
        if (FILE* f = nullptr; !_wfopen_s(&f, (g_cfg.path + L".log").c_str(), L"w, ccs=UTF-8")) { fwprintf(f, L"%s%s\n", e.message().c_str(), b); fclose(f); }
        if (!g_test) MessageBoxW(nullptr, (L"Dock 启动失败：" + wstring(e.message()) + b).c_str(), L"栖 Dock", MB_ICONERROR);
        return 1;
    }
    return 0;
}
