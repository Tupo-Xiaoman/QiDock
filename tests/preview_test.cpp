// 在单独的桌面上用五个测试窗口测量预览。不切换系统桌面，不向真实应用发送激活或关闭请求。
#define QIDOCK_PREVIEW_TEST
#include "../src/dock.cpp"
#include <chrono>
#include <cstdio>
#include <cassert>

bool g_test = true;
Config g_cfg;
namespace taskbar { bool Revealed() { return false; } }

using Clock = std::chrono::steady_clock;
static double Millis(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
struct PreviewFixture : DockEvents {
    HWND picked{};
    bool closing{};
    int calls{}, launches{}, menuFor = -1;
    Clock::time_point clicked{}, dispatched{};
    void OnClick(int, bool, POINT) override { ++launches; }
    void OnMenu(int i, POINT, HMONITOR) override { menuFor = i; }
    DockView* target{};
    vector<Item> row;
    int movesSaved{};
    bool reject{};
    bool OnReorder(int from, int to) override {
        assert(target && !target->drag_ && GetCapture() != target->input_);
        auto order = dockorder::Moved(row, from, to);
        assert(!order.empty());
        if (reject) return false;
        dockorder::Apply(row, order);
        assert(dockorder::Keys(row) == order);
        ++movesSaved;
        target->Sync(row);
        return true;
    }
    void OnPick(HWND win, bool close) override { dispatched = Clock::now(); ++calls; picked = win; closing = close; }
    void Run(UINT dpi) {
        MonitorInfo m;
        m.dpi = dpi; m.rc = { 0, 0, 2560, 1600 };
        Look look;
        vector<Item> items(3);
        items[0].kind = Item::Start;
        items[1].kind = Item::Search;
        auto& files = items[2];
        files.app.exe = L"C:\\Windows\\explorer.exe";
        files.app.key = logic::Lower(files.app.exe);
        files.app.name = L"文件资源管理器";
        files.pinned = true;
        vector<HWND> windows;
        for (int i = 0; i < 11; ++i) {
            auto title = L"窗口 " + std::to_wstring(i + 1) + L" - 文件资源管理器";
            HWND hwnd = CreateWindowW(L"STATIC", title.c_str(), WS_OVERLAPPEDWINDOW, 0, 0, 900 + 26 * i, 540,
                nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            assert(hwnd);
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            windows.push_back(hwnd);
        }
        files.wins.assign(windows.begin(), windows.begin() + 5);
        DockView v(m, true, look, this);
        v.Sync(items); v.Evaluate({}); g_gfx.Commit();
        auto send = [&](UINT msg, POINT p, WPARAM keys = 0) {
            p.y += m.rc.bottom - v.H_;
            assert(ScreenToClient(v.input_, &p));
            SendMessageW(v.input_, msg, keys, MAKELPARAM(p.x, p.y));
            g_gfx.Commit();
        };
        auto point = [&](int k, bool close = false) {
            auto& r = v.tiles_.at(k).rc;
            return POINT{ v.panelRc_.left + (close ? r.right - (int)(14 * v.s_) : (r.left + r.right) / 2),
                v.panelRc_.top + (close ? r.top + (int)(14 * v.s_) : (r.top + r.bottom) / 2) };
        };
        auto click = [&](POINT down, POINT up) {
            send(WM_LBUTTONDOWN, down, MK_LBUTTON);
            send(WM_LBUTTONUP, up);
        };
        auto open = [&] {
            send(WM_MOUSEMOVE, { (LONG)v.cells_[2].c, (LONG)(v.base_ - v.icon_ / 2) });
            assert(v.wantPanel_ == 2);
            auto start = Clock::now();
            SendMessageW(v.input_, WM_TIMER, T_PANEL, 0);
            g_gfx.Commit();
            auto ms = Millis(start);
            assert(v.panelFor_ == 2 && v.tiles_.size() == 5);
            return ms;
        };
        vector<double> creation, moves, picks, dispatch;
        for (int pass = 0; pass < 14; ++pass) {
            double ms = open();
            if (!pass) printf("DPI %u first open=%.3f ms\n", dpi, ms);
            if (pass > 1) creation.push_back(ms);
            for (int j = 0; j < 15; ++j) {
                int i = j % 5;
                auto p = point(i);
                auto start = Clock::now();
                send(WM_MOUSEMOVE, p);
                if (pass > 1) moves.push_back(Millis(start));
                assert(v.hotTile_ == i);
            }
            auto p = point(4);
            int n = calls;
            clicked = Clock::now();
            click(p, p);
            if (pass > 1) {
                picks.push_back(Millis(clicked));
                dispatch.push_back(std::chrono::duration<double, std::milli>(dispatched - clicked).count());
            }
            assert(calls == n + 1 && picked == windows[4] && !closing && v.panelFor_ == -1);
        }
        auto print = [&](const char* what, vector<double> times) {
            std::sort(times.begin(), times.end());
            printf("DPI %u %s median=%.3f ms p95=%.3f ms samples=%zu\n", dpi, what, times[times.size()/2],
                times[(times.size() * 95 - 1) / 100], times.size());
        };
        print("open", creation); print("move", moves); print("dispatch", dispatch); print("click", picks);
        open();
        auto accepts = [&](POINT p) {
            p.y += m.rc.bottom - v.H_;
            RECT bounds{};
            assert(GetWindowRect(v.input_, &bounds));
            if (!PtInRect(&bounds, p)) return false;
            HRGN region = CreateRectRgn(0, 0, 0, 0);
            int kind = GetWindowRgn(v.input_, region);
            bool hit = kind == ERROR || PtInRegion(region, p.x - bounds.left, p.y - bounds.top);
            DeleteObject(region);
            return hit;
        };
        auto pDock = POINT{ (LONG)v.cells_[1].c, (LONG)(v.base_ - v.icon_ / 2) };
        auto gap = POINT{ pDock.x, v.panelRc_.bottom + (LONG)(7 * v.s_) };
        auto blank = POINT{ v.panelRc_.left + 2, pDock.y };
        assert(accepts(point(0)) && accepts(point(4)) && accepts(pDock) && accepts(gap));
        POINT overSearch{ pDock.x, point(1).y };
        send(WM_MBUTTONUP, overSearch);
        send(WM_RBUTTONUP, overSearch);
        bool blocked = accepts(blank);
        send(WM_MOUSEMOVE, gap);
        printf("DPI %u blank intercepted=%d, accidental launches=%d, menu index=%d, preview on crossing=%d\n",
            dpi, (int)blocked, launches, menuFor, v.panelFor_);
        assert(!blocked && launches == 0 && menuFor == 2 && v.panelFor_ == 2);
        for (int pass = 0; pass < 3; ++pass) {
            auto tile = point(4);
            click(tile, tile);
            assert(v.panelFor_ < 0 && accepts(pDock) && !accepts(blank) && !accepts(tile) && !accepts(gap));
            if (pass == 1) v.Evaluate({});
            if (pass == 2) {
                send(WM_MOUSELEAVE, pDock);
                assert(!v.hover_ && IsRectEmpty(&v.maskedDock_));
            }
            assert(accepts(pDock) && !accepts(tile));
            open();
            assert(accepts(point(0)) && accepts(point(4)) && accepts(gap) && !accepts(blank));
        }
        send(WM_MOUSEMOVE, point(1));
        assert(!v.hotClose_ && v.x_.Brush() == v.previewClose_);
        send(WM_MOUSEMOVE, point(1, true));
        assert(v.hotClose_ && v.x_.Brush() == v.previewCloseHot_);
        send(WM_MOUSEMOVE, point(1));
        assert(!v.hotClose_ && v.x_.Brush() == v.previewClose_);
        auto text1 = v.titles_[0].image.brush;
        int limit = v.titles_[0].limit;
        assert(v.Title(windows[0], limit, L"").brush == text1);
        assert(SetWindowTextW(windows[0], L"标题变化"));
        auto text2 = v.Title(windows[0], limit, L"").brush;
        assert(text2 != text1 && v.titles_[0].image.text == L"标题变化");
        assert(v.Title(windows[0], limit - 1, L"").brush != text2);
        assert(v.cells_[2].running && !v.cells_[2].active);
        auto center = v.cells_[2].c;
        files.active = true;
        v.Sync(items);
        assert(v.cells_[2].indicator && v.cells_[2].active && v.activeWidth_ > v.dotSize_ && v.cells_[2].c == center);
        files.active = false;
        v.Sync(items);
        assert(!v.cells_[2].active && v.cells_[2].running && v.cells_[2].c == center);
        auto oldPid = v.tiles_[0].pid;
        v.tiles_[0].pid = 0;
        int before = calls;
        click(point(0, true), point(0, true));
        assert(calls == before);
        v.tiles_[0].pid = oldPid;
#ifndef PREVIEW_BASELINE
        auto firstPanel = v.panel_;
        std::reverse(files.wins.begin(), files.wins.end());
        v.Sync(items);
        assert(v.panel_ == firstPanel && v.tiles_[3].win == windows[3]);
        std::reverse(files.wins.begin(), files.wins.end());
#endif
        int n = calls;
        click(point(1), point(2));
        click(point(3, true), point(3));
        assert(calls == n);
        auto p = point(3, true);
        send(WM_MOUSEMOVE, p); click(p, p);
        assert(calls == n + 1 && picked == windows[3] && closing && v.panelFor_ == 2);
        n = calls;
        send(WM_LBUTTONDOWN, point(2), MK_LBUTTON);
        files.wins.erase(files.wins.begin() + 2);
        v.Sync(items);
        send(WM_LBUTTONUP, point(2));
        assert(calls == n);
        files.wins = windows; v.Sync(items);
        send(WM_MOUSEWHEEL, point(0), MAKEWPARAM(0, -WHEEL_DELTA));
        assert(v.page_ == 1 && v.tiles_.size() == 3);
        click(point(2), point(2));
        assert(picked == windows.back() && !closing);
        assert(accepts(pDock) && !accepts(blank));
        v.SetLabel(1);
        auto labelBrush = v.label_.Brush();
        v.SetLabel(2); v.SetLabel(1);
        assert(v.label_.Brush() == labelBrush);
        files.wins.clear(); v.Sync(items);
        assert(v.titles_.empty());
        target = &v;
        row = items;
        Item loose = files;
        loose.app.key = L"test-unpinned";
        loose.pinned = false;
        loose.wins.push_back(windows.front());
        row.push_back(loose);
        for (auto kind : { Item::Sep, Item::Studio, Item::Tray, Item::Calendar, Item::Trash })
            row.emplace_back().kind = kind;
        v.Sync(row); v.Evaluate({});
        auto at = [&](int k) { return POINT{ (LONG)v.cells_[k].c, (LONG)(v.base_ - v.icon_ / 2) }; };
        auto begin = [&](int from, int to) {
            int changes = movesSaved;
            auto source = at(from), dest = at(to);
            send(WM_MOUSEMOVE, source);
            send(WM_LBUTTONDOWN, source, MK_LBUTTON);
            send(WM_MOUSEMOVE, {source.x + 2,source.y}, MK_LBUTTON);
            assert(!v.drag_);
            send(WM_TIMER, {}, T_PANEL);
            assert(v.panelFor_ < 0);
            send(WM_MOUSEMOVE, dest, MK_LBUTTON);
            assert(v.drag_ && v.heldIcon_ && v.dropSlot_ && v.dropIndex_ == to && GetCapture() == v.input_);
            assert(changes == movesSaved && v.cells_[from].cell.Opacity() == 0.f);
        };
        auto move = [&](int from, int to) {
            auto expected = dockorder::Moved(row, from, to);
            int changes = movesSaved;
            begin(from, to);
            float centerAfter = v.dropCenter_;
            send(WM_LBUTTONUP, at(to));
            assert(movesSaved == changes + 1 && !v.drag_ && !v.heldIcon_ && !v.dropSlot_);
            assert(GetCapture() != v.input_ && dockorder::Keys(row) == expected);
            assert(v.cells_[to].c == centerAfter && v.cells_[to].cell.Opacity() == 1.f);
        };
        auto original = dockorder::Keys(row);
        move(3, 0);                         // 运行中的临时应用移到开始左侧
        assert(!row.front().pinned && row.front().wins == loose.wins);
        move(0, 3);
        move(2, 4); move(4, 2);             // 穿过宽度不同的分隔线
        move(0, 8); move(8, 0);             // 开始
        move(1, 6); move(6, 1);             // 搜索
        move(8, 0); move(0, 8);             // 回收站
        assert(dockorder::Keys(row) == original);
        int changes = movesSaved;
        begin(3, 1); send(WM_KEYDOWN, {}, VK_ESCAPE); send(WM_LBUTTONUP, at(1));
        begin(3, 8); send(WM_CANCELMODE, {}); send(WM_LBUTTONUP, at(8));
        begin(3, 0); ReleaseCapture(); send(WM_LBUTTONUP, at(0));
        begin(3, 2); send(WM_LBUTTONUP, {at(1).x, 0});
        begin(3, 1); send(WM_LBUTTONUP, at(3));
        begin(3, 1); reject = true; send(WM_LBUTTONUP, at(1)); reject = false;
        begin(3, 1);
        auto less = row; less.erase(less.begin() + 3);
        v.Sync(less); send(WM_LBUTTONUP, at(1));
        assert(!v.drag_ && movesSaved == changes && launches == 0 && dockorder::Keys(row) == original);
        v.Sync(row);
        click(at(3), at(3));
        assert(launches == 1 && movesSaved == changes);
        printf("DPI %u Dock drag passed: %d moves, 7 cancel/failure paths, regular click\n", dpi, movesSaved);
        target = nullptr;
        for (auto h : windows) DestroyWindow(h);
    }
};
int wmain() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    auto name = L"QiDockPreviewTest" + std::to_wstring(GetCurrentProcessId());
    HDESK d = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, DESKTOP_CREATEWINDOW | DESKTOP_CREATEMENU |
        DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS | DESKTOP_ENUMERATE, nullptr);
    if (!d || !SetThreadDesktop(d) || FindWindowW(L"Progman", nullptr) || FindWindowW(L"QiDockInput", nullptr)) return 7;
    if (FAILED(OleInitialize(nullptr))) return 9;
    HWND owner = CreateWindowW(L"STATIC", L"QiDock host", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    assert(owner);
    g_gfx.Init();
    for (UINT dpi : { 96, 144, 192 }) PreviewFixture{}.Run(dpi);
    puts("Preview interaction passed");
    return 0;
}
