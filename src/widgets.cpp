// 桌面：玻璃卡片的外壳、网格摆放、收纳盒、所有操作。卡片里面的内容在 faces.cpp。
#include "widgets.h"
#include "desktop.h"
#include "helper.h"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <thread>

using winrt::Windows::Foundation::TimeSpan;
extern bool g_test;
static TimeSpan Ms(int ms) { return std::chrono::duration_cast<TimeSpan>(std::chrono::milliseconds(ms)); }
static const wchar_t* kNum = L"Segoe UI Variable Display";
static const wchar_t* kIcons = L"Segoe Fluent Icons";
enum { T_PERF = 1, T_SEC, T_SCAN, T_FOCUS, T_CALM, T_HOLD, T_DROP, T_EDGE, T_DISMISS };
enum { WM_WAVE = WM_APP + 10, WM_ICON, WM_FILES, WM_LUM, WM_INK };
static const float kUnit = 192, kGap = 16, kWide = 400;
static const float kGridY = 44, kPadL = 15, kCellW = 74, kOut = 6;
static constexpr int BOX = 100, POP = 100000;
enum { Z_CLOSE = -1, Z_SIZE = -2, Z_TITLE = 1, Z_OPEN = 2 };

const wchar_t* Desk::Name(int k) {
    static const wchar_t* n[] = { L"时间", L"日历", L"收纳盒", L"音乐", L"电脑状态", L"待办", L"专注", L"倒数日" };
    return n[k];
}
vector<int> Desk::Sizes(int k) {
    if (k == Boxes) return { S, M, L, T };
    if (k == Todo) return { M, L };
    if (k == Focus || k == Count) return { S };
    return { S, M };
}

// ---- Windows 自己的桌面图标 ----
namespace deskicons {
static HWND List() {
    HWND v = FindWindowExW(FindWindowW(L"Progman", nullptr), nullptr, L"SHELLDLL_DefView", nullptr);
    for (HWND w = nullptr; !v && (w = FindWindowExW(nullptr, w, L"WorkerW", nullptr));) v = FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr);
    return v ? FindWindowExW(v, nullptr, L"SysListView32", nullptr) : nullptr;
}
void Hide() { HWND h = List(); if (h && IsWindowVisible(h)) ShowWindowAsync(h, SW_HIDE); }
void Show() {
    DWORD off = 0, n = sizeof off;                   // 用户本来就在系统里关掉了桌面图标，那就别多事
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"HideIcons", RRF_RT_REG_DWORD, nullptr, &off, &n);
    HWND h = List();
    if (h && !off && !IsWindowVisible(h)) ShowWindowAsync(h, SW_SHOWNA);
}
}

// ---- 读图标的小帮手：另开一个自己，读完就退出 ----
// 系统读图标时会带进来一大堆组件，还可能有别的软件装的插件；放在外面，主程序又小又稳。
namespace iconhelper {
static bool Read(HANDLE h, void* to, DWORD n) { for (DWORD got; n; n -= got, to = (char*)to + got) if (!ReadFile(h, to, n, &got, nullptr) || !got) return false; return true; }
int Serve(int px) {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (px < 8 || px > 512) return 1;
    SetHandleInformation(in, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out, HANDLE_FLAG_INHERIT, 0);
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    for (DWORD n; Read(in, &n, 4) && n && n < 32768;) {
        wstring p(n, 0);
        if (!Read(in, p.data(), n * 2)) break;
        auto b = LoadFileIcon(p, px);
        DWORD w;
        if (b.px.size() != (size_t)px * px || !WriteFile(out, b.px.data(), (DWORD)b.px.size() * 4, &w, nullptr) || w != b.px.size() * 4) break;
    }
    return 0;
}
// 把壁纸画一遍，缩成一张 64×36 的明暗小图写到标准输出。原图很大，所以放在外面做，做完进程就没了
constexpr int MW = 64, MH = 36;
int Bright(int l, int t, int r, int b) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HWND p = FindWindowW(L"Progman", nullptr), w = FindWindowExW(p, nullptr, L"WorkerW", nullptr);
    if (!w) w = p;
    RECT rc;
    if (!w || !GetWindowRect(w, &rc)) return 1;
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    HDC s = GetDC(nullptr), m = CreateCompatibleDC(s);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB };
    uint32_t* px = nullptr;
    HBITMAP bmp = CreateDIBSection(m, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
    if (!bmp) return 1;
    SelectObject(m, bmp);
    if (!PrintWindow(w, m, 2 /* 连显卡画的内容一起 */)) return 1;
    GdiFlush();
    BYTE out[MW * MH]; bool any = false;
    for (int j = 0; j < MH; j++) for (int i = 0; i < MW; i++) {
        float sum = 0; int n = 0;
        for (int v = 0; v < 6; v++) for (int u = 0; u < 6; u++) {
            int x = l - rc.left + (int)((i + (u + .5f) / 6) * (r - l) / MW), y = t - rc.top + (int)((j + (v + .5f) / 6) * (b - t) / MH);
            if (x < 0 || y < 0 || x >= W || y >= H) continue;
            uint32_t c = px[(size_t)y * W + x];
            any |= (c & 0xFFFFFF) != 0;
            sum += .299f * ((c >> 16) & 255) + .587f * ((c >> 8) & 255) + .114f * (c & 255); n++;
        }
        out[j * MW + i] = (BYTE)(n ? sum / n : 0);
    }
    DWORD n;
    return any && WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), out, sizeof out, &n, nullptr) ? 0 : 1;
}
static vector<BYTE> Map(RECT rc, std::stop_token stop) {
    wstring args = L"--bright";
    for (LONG v : { rc.left, rc.top, rc.right, rc.bottom }) args += L" " + std::to_wstring(v);
    Child child;
    vector<BYTE> result(MW * MH);
    if (!child.Start(args, stop) || !child.Request({}, result.data(), (DWORD)result.size(), 5000)) return {};
    return result;
}
}

// ---- 输入框 ----
struct Ask { std::function<void(const wstring&)> done; bool file = false, over = false; };
static LRESULT CALLBACK AskProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    auto* a = (Ask*)ref;
    bool ok = (m == WM_KEYDOWN && w == VK_RETURN) || m == WM_KILLFOCUS, out = m == WM_KEYDOWN && w == VK_ESCAPE;
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE)) return 0;
    if (m == WM_NCDESTROY) { RemoveWindowSubclass(h, AskProc, 1); auto r = DefSubclassProc(h, m, w, l); delete a; return r; }
    if ((ok || out) && !a->over) {
        a->over = true;
        wchar_t b[256]{};
        GetWindowTextW(h, b, 256);
        wstring t = b;
        if (!a->file) {
            while (!t.empty() && (iswspace(t.front()) || t.front() == L'"')) t.erase(0, 1);
            while (!t.empty() && (iswspace(t.back()) || t.back() == L'"')) t.pop_back();
        }
        PostMessageW(h, WM_CLOSE, 0, 0);
        auto done = std::move(a->done);
        if (ok && !t.empty()) done(t);
        if (m == WM_KEYDOWN || !IsWindow(h)) return 0;
    }
    return DefSubclassProc(h, m, w, l);
}
LRESULT AskColor(HDC dc) {
    static HBRUSH b = CreateSolidBrush(RGB(38, 39, 45));
    SetTextColor(dc, RGB(255, 255, 255)); SetBkColor(dc, RGB(38, 39, 45));
    return (LRESULT)b;
}
void AskText(HWND owner, RECT at, float px, const wstring& now, const wchar_t* hint, std::function<void(const wstring&)> done, int selectEnd) {
    static HWND last;
    if (last && IsWindow(last)) return;
    HWND e = last = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"EDIT", L"", WS_POPUP | ES_AUTOHSCROLL, at.left, at.top, at.right - at.left, at.bottom - at.top, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!e) return;
    static HFONT f;
    if (f) DeleteObject(f);
    f = CreateFontW(-(int)px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
    SendMessageW(e, WM_SETFONT, (WPARAM)f, FALSE);
    SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG((int)(px * .75f), (int)(px * .75f)));
    SendMessageW(e, EM_LIMITTEXT, selectEnd >= 0 ? 255 : 60, 0);
    int h = at.bottom - at.top, pad = std::max(0, (h - (int)(px * 1.42f)) / 2);
    RECT box{ (LONG)(px * .75f), pad, at.right - at.left - (LONG)(px * .75f), h - pad / 2 };
    SendMessageW(e, EM_SETRECTNP, 0, (LPARAM)&box);
    SendMessageW(e, EM_SETCUEBANNER, TRUE, (LPARAM)hint);
    SetWindowTextW(e, now.c_str());
    SendMessageW(e, EM_SETSEL, 0, selectEnd);
    DWORD round = 2 /* 圆角 */;
    DwmSetWindowAttribute(e, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof round);
    SetWindowSubclass(e, AskProc, 1, (DWORD_PTR) new Ask{ std::move(done), selectEnd >= 0 });
    ShowWindow(e, g_test ? SW_SHOWNA : SW_SHOW);
    if (g_test) return;                                 // 自动测试时不抢用户正在用的窗口
    SetForegroundWindow(e);
    SetFocus(e);
}

// ---- 开始和结束 ----
Desk::Desk(const MonitorInfo& m, Look look, float dockTop) : mon_(m), look_(look), dockTop_(dockTop) {
    static bool reg = [] {
        WNDCLASSW w{};
        w.hInstance = GetModuleHandleW(nullptr);
        w.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        w.lpfnWndProc = Proc;
        w.lpszClassName = L"QiDeskInput";
        RegisterClassW(&w);
        w.lpfnWndProc = DefWindowProcW;
        w.lpszClassName = L"QiDeskVisual";
        return RegisterClassW(&w) != 0;
    }();
    (void)reg;
    if (mon_.id.empty()) mon_.id = L"screen";
    W_ = m.rc.right - m.rc.left; H_ = m.rc.bottom - m.rc.top;
    DWORD ex = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
    visual_ = CreateWindowExW(ex | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"QiDeskVisual", L"", WS_POPUP, m.rc.left, m.rc.top, W_, H_, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    input_ = CreateWindowExW(ex | WS_EX_ACCEPTFILES, L"QiDeskInput", L"QiDesk", WS_POPUP, m.rc.left, m.rc.top, W_, H_, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    auto& c = g_gfx.comp;
    ease_ = c.CreateCubicBezierEasingFunction({ .16f, 1.f }, { .3f, 1.f });
    target_ = g_gfx.Target(visual_);
    auto layer = [&] { auto v = c.CreateContainerVisual(); v.Size({ (float)W_, (float)H_ }); return v; };
    all_ = layer(); layer_ = layer(); top_ = layer(); scene_ = layer(); wave_ = layer(); floor_ = layer();
    target_.Root(all_);
    wave_.Opacity(0);
    for (auto v : { wave_, floor_, layer_, top_ }) all_.Children().InsertAtTop(v);
    light_ = c.CreatePropertySet();
    for (auto k : { L"X", L"Y", L"On" }) light_.InsertScalar(k, 0);
    Behind();
    media_ = g_sound.Media();
    focus_.Reset(g_cfg.focusMin);
    const bool initial = !g_cfg.made && g_cfg.boxes.empty() && g_cfg.cards.empty() && g_cfg.places.empty();
    if (initial) Defaults();
    Metrics();
    day_ = g_cfg.style.day;
    for (auto& v : line_) v = -1;
    AskMap();
    LoadPlaces();
    Style();
    Scan(initial);
    for (auto& d : cards_) MakeVisual(d);
    Layout(false);
    int n = 0;
    if (look_.animate) for (auto& d : cards_) if (d.gx >= 0) {          // 登场：依次从两边滑进来
        auto o = c.CreateVector3KeyFrameAnimation();
        o.InsertKeyFrame(0, { d.x + (d.x < W_ / 2 ? -16.f : 16.f) * k_, d.y, 0 });
        o.InsertKeyFrame(1, { d.x, d.y, 0 }, ease_);
        int delay = std::min(n++, 8) * 14;
        o.Duration(Ms(280)); o.DelayTime(Ms(delay)); o.DelayBehavior(wuc::AnimationDelayBehavior::SetInitialValueBeforeDelay);
        d.root.StartAnimation(L"Offset", o);
        d.root.Opacity(0);
        g_gfx.Fade(d.root, 1, 180, delay);
    }

    // 音浪：Dock 正上方一排细柱
    float bw = std::max(2.f, P(5)), gap = P(6.5f), tall = P(120), x0 = std::round((W_ - Spectrum::N * (bw + gap) + gap) / 2), y0 = dockTop_ - P(26);
    for (int i = 0; i < Spectrum::N; i++) {
        auto b1 = c.CreateSpriteVisual();
        b1.Size({ bw, tall }); b1.CenterPoint({ 0, tall, 0 });
        b1.Offset({ x0 + i * (bw + gap), y0 - tall, 0 });
        b1.Scale({ 1, .02f, 1 });
        wave_.Children().InsertAtTop(b1);
        bars_.push_back(b1);
    }
    WaveInk();

    for (auto& id : { FOLDERID_Desktop, FOLDERID_PublicDesktop }) {      // 桌面文件夹里有增减时，系统会叫醒我们；平时不占用任何东西
        PWSTR p = nullptr;
        if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p))) continue;
        Eye e{ FindFirstChangeNotificationW(p, FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME) };
        CoTaskMemFree(p);
        if (e.h == INVALID_HANDLE_VALUE) continue;
        RegisterWaitForSingleObject(&e.wait, e.h, [](void* w, BOOLEAN) { PostMessageW((HWND)w, WM_FILES, 0, 0); }, input_, INFINITE, WT_EXECUTEONLYONCE);
        eyes_.push_back(e);
    }
    for (HWND h : { visual_, input_ }) SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SyncDesktop();
    visible_ = false;
    SetVisible(true);
    alive_ = true;
}

Desk::~Desk() {
    alive_ = false;
    if (boxOwner_) DestroyWindow(boxOwner_);
    if (menuOwner_) DestroyWindow(menuOwner_);
    gen_++;
    iconWorker_.request_stop();
    mapWorker_.request_stop();
    if (iconWorker_.joinable()) iconWorker_.join();
    if (mapWorker_.joinable()) mapWorker_.join();
    onChanged = nullptr;
    g_spec.Stop();
    Blink(false);
    Gfx::Free(wall_);
    if (target_) { target_.Root(nullptr); target_.Close(); }
    SetWindowLongPtrW(input_, GWLP_USERDATA, 0);
    DestroyWindow(input_);
    DestroyWindow(visual_);
}

void Desk::Blink(bool again) {                       // 看完一次，要重新盯上才会有下一次通知
    for (auto& e : eyes_) {
        if (e.wait) UnregisterWaitEx(e.wait, INVALID_HANDLE_VALUE);
        e.wait = nullptr;
        if (!again) { FindCloseChangeNotification(e.h); continue; }
        while (WaitForSingleObject(e.h, 0) == WAIT_OBJECT_0) if (!FindNextChangeNotification(e.h)) break;
        RegisterWaitForSingleObject(&e.wait, e.h, [](void* w, BOOLEAN) { PostMessageW((HWND)w, WM_FILES, 0, 0); }, input_, INFINITE, WT_EXECUTEONLYONCE);
    }
    if (!again) eyes_.clear();
}
void Desk::Behind() {                                // 整块屏只取一份实时壁纸，所有卡片共用
    HWND d = FindWindowW(L"Progman", nullptr);
    RECT r{};
    if (d) GetWindowRect(d, &r);
    if (d == wallWin_ && EqualRect(&r, &wallRc_) && wall_.visual) return;
    Gfx::Free(wall_);
    wallWin_ = d; wallRc_ = r;
    if (!d) return;
    wall_ = g_gfx.MakeThumb(visual_, d, { mon_.rc.left - r.left, mon_.rc.top - r.top, mon_.rc.right - r.left, mon_.rc.bottom - r.top }, { W_, H_ });
    if (wall_.visual) scene_.Children().InsertAtTop(wall_.visual);
}

// 平时只读屏幕最边上露出来的两条细线，看壁纸换了没有；换了才请小帮手去看整张
void Desk::Sample() {
    float now[48], diff = 0; int n = 0;
    HDC s = GetDC(nullptr), m = CreateCompatibleDC(s);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), 1, -H_, 1, 32, BI_RGB };
    uint32_t* px = nullptr;
    HBITMAP b = CreateDIBSection(m, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
    if (!b) { DeleteDC(m); ReleaseDC(nullptr, s); return; }
    auto old = SelectObject(m, b);
    for (int k = 0; k < 2; k++) {
        int x = k ? mon_.rc.right - 4 : mon_.rc.left + 3;
        BitBlt(m, 0, 0, 1, H_, s, x, mon_.rc.top, SRCCOPY);
        GdiFlush();
        for (int i = 0; i < 24; i++) {
            int y = (int)((i + .5f) / 24 * std::min((float)H_, dockTop_));
            auto& v = now[k * 24 + i]; v = -1;
            wchar_t c[16]{};
            GetClassNameW(GetAncestor(WindowFromPoint({ x, mon_.rc.top + y }), GA_ROOT), c, 16);
            if (wcscmp(c, L"Progman") && wcscmp(c, L"WorkerW") && wcscmp(c, L"QiDeskInput")) continue;
            uint32_t p = px[y];
            v = (.299f * ((p >> 16) & 255) + .587f * ((p >> 8) & 255) + .114f * (p & 255)) / 255;
            if (line_[k * 24 + i] >= 0) { diff += std::abs(v - line_[k * 24 + i]); n++; }
        }
    }
    SelectObject(m, old);
    // 音浪背后那一条单独看：两边亮、中间暗的壁纸很常见
    bi.bmiHeader.biWidth = 256; bi.bmiHeader.biHeight = -1;
    uint32_t* q = nullptr;
    if (HBITMAP b2 = CreateDIBSection(m, &bi, DIB_RGB_COLORS, (void**)&q, nullptr, 0)) {
        int y = mon_.rc.top + (int)(dockTop_ - P(80)), x0 = (mon_.rc.left + mon_.rc.right - 256) / 2; float lum = 0; int k = 0;
        old = SelectObject(m, b2);
        BitBlt(m, 0, 0, 256, 1, s, x0, y, SRCCOPY); GdiFlush();
        for (int i = 4; i < 256; i += 12) {
            wchar_t c[16]{};
            GetClassNameW(GetAncestor(WindowFromPoint({ x0 + i, y }), GA_ROOT), c, 16);
            if (wcscmp(c, L"Progman") && wcscmp(c, L"WorkerW") && wcscmp(c, L"QiDeskInput")) continue;
            lum += (.299f * ((q[i] >> 16) & 255) + .587f * ((q[i] >> 8) & 255) + .114f * (q[i] & 255)) / 255; k++;
        }
        if (k > 8 && !waving_) { bool d = lum / k > .58f; if (d != waveDay_) { waveDay_ = d; if (alive_) WaveInk(); } }
        SelectObject(m, old); DeleteObject(b2);
    }
    DeleteObject(b); DeleteDC(m); ReleaseDC(nullptr, s);
    bool moved = n >= 8 && diff / n > .05f;
    for (int i = 0; i < 48; i++) if (now[i] >= 0 && (line_[i] < 0 || moved)) line_[i] = now[i];
    // 壁纸一直在动的话，看得越来越稀，最多两分钟一次
    if (!moved) { wait_ = wait_ > 8000 ? wait_ / 2 : 0; if (!map_.empty()) return; }
    if (GetTickCount64() - askedAt_ < std::max<DWORD>(wait_, map_.empty() ? 30000 : 0)) { if (moved) for (auto& v : line_) if (v >= 0) v = v > .5f ? v - .2f : v + .2f; return; }     // 还没到时候：先记着，下回再看
    wait_ = std::clamp<DWORD>(wait_ * 2, 8000, 120000);
    AskMap();
}
void Desk::AskMap() {
    if (mapBusy_) return;
    askedAt_ = GetTickCount64();
    // 先按上次的字色绘制，采样完成后再校正，不阻塞界面线程。
    mapBusy_ = true;
    try {
        mapWorker_ = std::jthread([this, h = input_, rc = mon_.rc](std::stop_token stop) {
            try {
                auto m = iconhelper::Map(rc, stop);
                std::lock_guard guard(imageLock_);
                readyMap_ = std::move(m);
            } catch (...) {}
            if (!stop.stop_requested()) PostMessageW(h, WM_LUM, 0, 0);
        });
    } catch (...) { mapBusy_ = false; }
}
void Desk::TakeMap(vector<BYTE> m) {
    if (m.size() != iconhelper::MW * iconhelper::MH) return;
    map_ = std::move(m);
    float sum = 0;
    for (auto v : map_) sum += v / 255.f;
    bool d = g_cfg.style.ink ? g_cfg.style.ink == 2 : sum / map_.size() > .5f;
    if (d == day_) return;
    day_ = g_cfg.style.day = d;
    if (alive_) g_cfg.SaveStyle();
}
void Desk::Judge(Card& c) {
    using namespace iconhelper;
    float x = c.popup ? c.x : x0_ + c.gx * Half(), y = c.popup ? c.y : y0_ + c.gy * Half(), w = c.popup ? c.w : Side(c.gw), h = c.popup ? c.h : Side(c.gh);
    bool day = day_;
    if (!map_.empty() && (c.popup || c.gx >= 0)) {
        int l = std::clamp((int)(x / W_ * MW), 0, MW - 1), r = std::clamp((int)((x + w) / W_ * MW), l, MW - 1);
        int t = std::clamp((int)(y / H_ * MH), 0, MH - 1), b = std::clamp((int)((y + h) / H_ * MH), t, MH - 1);
        vector<BYTE> v;
        for (int j = t; j <= b; j++) for (int i = l; i <= r; i++) v.push_back(map_[(size_t)j * MW + i]);
        std::sort(v.begin(), v.end());
        c.lo = v[v.size() / 10] / 255.f; c.hi = v[v.size() - 1 - v.size() / 10] / 255.f;
        day = (c.lo + c.hi) / 2 > (!c.judged ? .46f : c.day ? .42f : .50f);      // 已经定了的，差一点点不来回换
    }
    c.day = g_cfg.style.ink ? g_cfg.style.ink == 2 : day;
    c.judged = !map_.empty();                          // 壁纸还没看到时先沿用上次的，不算定了
}
void Desk::Rejudge() {                                // 壁纸换了，或者卡片挪了地方
    inkPending_ = drag_ || lift_.on || pull_.side || press_ >= 0 || selecting_;
    if (inkPending_) return;
    for (auto& c : cards_) if (c.root && (c.popup || c.gx >= 0)) {
        bool day = c.day; float lo = c.lo, hi = c.hi;
        Judge(c);
        if (c.day == day && std::abs(c.lo - lo) < .1f && std::abs(c.hi - hi) < .1f) { c.lo = lo; c.hi = hi; continue; }
        Glaze(c);
        if (c.day == day) continue;
        Refill(c);
        if (look_.animate) { c.body.Opacity(0); g_gfx.Fade(c.body, 1, 260); }
    }
}

// ---- 摆放 ----
void Desk::Metrics() {
    // 按屏幕高度整体缩放；笔记本屏离得近但小，稍微放大一点
    k_ = std::min(H_ / 1440.f * (mon_.internal ? 1.12f : 1.f), W_ * .21f / kWide) * g_cfg.style.scale / 100;
    float step = Half(), top = P(44), low = dockTop_ - P(10);
    cols_ = std::max(4, (int)((W_ - 2 * P(28) + P(kGap)) / step));
    rows_ = std::max(4, (int)((low - top + P(kGap)) / step));
    x0_ = std::round((W_ - cols_ * step + P(kGap)) / 2);
    y0_ = top;
}
static int SizeName(int w, int h) { return w == 2 && h == 2 ? Desk::S : w == 4 && h == 2 ? Desk::M : w == 4 && h == 4 ? Desk::L : w == 4 && h == 6 ? Desk::T : Desk::Free; }
Desk::Card& Desk::NewCard(int uid, int gw, int gh) {
    Card c;
    c.uid = uid; c.size = SizeName(gw, gh); c.gw = gw; c.gh = gh;
    c.kind = uid >= BOX ? Boxes : (Kind)uid;
    c.box = uid >= BOX ? (uid % POP) - BOX : -1;
    cards_.push_back(c);
    return cards_.back();
}
void Desk::Defaults() {
    for (int i = 0; i < logic::BoxCount; i++) g_cfg.boxes.push_back({ i, logic::kBoxNames[i] });
    g_cfg.inbox = logic::Docs;
    for (int k : { Clock, Calendar, Music, Perf, Todo }) g_cfg.cards.push_back({ k, 4, 2 });
    for (int k : { Focus, Count }) g_cfg.cards.push_back({ k, 2, 2 });
    for (int i = 0; i < logic::BoxCount; i++) g_cfg.cards.push_back({ BOX + i, i == logic::Study || i == logic::Docs ? 2 : 4, 2 });
}
void Desk::LoadPlaces() {
    cards_.clear();
    struct Place { int x, y, w, h; };
    std::map<int, Place> at;
    int from = cols_;
    auto read = [&](const wstring& t) {
        size_t p = t.find(L'|');
        if (p == wstring::npos) return;
        from = std::max(1, _wtoi(t.c_str()));
        while (p != wstring::npos) { int u; Place a; if (swscanf_s(t.c_str() + p + 1, L"%d,%d,%d,%d,%d", &u, &a.x, &a.y, &a.w, &a.h) == 5) at[u] = a; p = t.find(L';', p + 1); }
    };
    if (auto i = g_cfg.places.find(mon_.id); i != g_cfg.places.end()) read(i->second);
    else if (!g_cfg.places.empty()) read(g_cfg.places.begin()->second);     // 第一次用这块屏：照着另一块屏的摆法来
    else {
        int r = cols_ - 4;
        at = { { Clock, { 0, 0 } }, { Calendar, { 0, 2 } }, { BOX + logic::Create, { 0, 4 } }, { BOX + logic::Ai, { 0, 6 } }, { BOX + logic::Code, { 0, 8 } }, { BOX + logic::Study, { 0, 10 } }, { BOX + logic::Docs, { 2, 10 } },
            { Music, { r, 0 } }, { Perf, { r, 2 } }, { Todo, { r, 4 } }, { Focus, { r, 6 } }, { Count, { r + 2, 6 } }, { BOX + logic::Media, { r, 8 } }, { BOX + logic::Tools, { r, 10 } } };
    }
    vector<logic::Slot> v;
    for (auto& c : g_cfg.cards) {
        if (At(c.uid) || (c.uid >= BOX ? !g_cfg.FindBox(c.uid - BOX) : c.uid >= Kinds || c.uid == Boxes)) continue;
        auto p = at.find(c.uid);
        bool own = p != at.end() && p->second.w >= 2 && p->second.h >= 2;       // 大小也是每块屏各记各的
        auto& d = NewCard(c.uid, std::min(own ? p->second.w : c.w, cols_), std::min(own ? p->second.h : c.h, rows_));
        d.gx = p == at.end() ? -1 : p->second.x; d.gy = p == at.end() ? -1 : p->second.y;
        v.push_back({ d.uid, d.gx, d.gy, d.gw, d.gh });
    }
    Apply(logic::Refit(v, from, cols_, rows_));
    Squeeze();
}
void Desk::Squeeze() {                                // 换到小屏后放不下的，先缩成最小再找地方，别凭空消失
    for (auto& c : cards_) if (!c.popup && c.gx < 0 && c.gw * c.gh > 4) {
        logic::Slot s{ c.uid, 0, 0, c.kind == Todo ? 3 : 2, 2 };
        if (logic::Nearest(Slots(), s, cols_, rows_)) Apply({ s });
    }
}
void Desk::SavePlaces(bool withBoxes) {
    wstring t = std::to_wstring(cols_) + L"h|";
    g_cfg.cards.clear();
    for (auto& c : cards_) if (!c.popup) {
        g_cfg.cards.push_back({ c.uid, c.gw, c.gh });
        if (c.gx < 0) continue;
        if (t.back() != L'|') t += L';';
        for (int v : { c.uid, c.gx, c.gy, c.gw }) t += std::to_wstring(v) + L",";
        t += std::to_wstring(c.gh);
    }
    g_cfg.places[mon_.id] = t;
    if (withBoxes) g_cfg.SaveBoxes(true);
    else g_cfg.SaveDesk(true);
}
vector<logic::Slot> Desk::Slots() {
    vector<logic::Slot> v;
    for (auto& c : cards_) if (!c.popup) v.push_back({ c.uid, c.gx, c.gy, c.gw, c.gh });
    return v;
}
void Desk::Apply(const vector<logic::Slot>& v) { for (auto& s : v) if (auto* c = At(s.id)) { c->gx = s.x; c->gy = s.y; c->gw = s.w; c->gh = s.h; c->size = SizeName(s.w, s.h); } }
void Desk::Layout(bool animate, int skip) {
    float step = Half();
    for (auto& c : cards_) {
        if (c.popup) continue;
        bool show = c.gx >= 0;
        c.root.IsVisible(show);
        c.x = show ? std::round(x0_ + c.gx * step) : -9999.f; c.y = show ? std::round(y0_ + c.gy * step) : 0.f;
        if (c.uid == skip) continue;
        if (animate && show) { g_gfx.Spring(c.root, L"Offset.X", c.x, .8f, 52); g_gfx.Spring(c.root, L"Offset.Y", c.y, .8f, 52); }
        else { for (auto n : { L"Offset", L"Offset.X", L"Offset.Y" }) c.root.StopAnimation(n); c.root.Offset({ c.x, c.y, 0 }); }
    }
    Region();
    if (!drag_ && !pull_.side && !selecting_) DrawSurface();
    PostMessageW(input_, WM_INK, 0, 0);                // 换了地方，字色也重新看一眼
}
void Desk::Region() {
    if (passThrough_) {
        SetWindowLongPtrW(input_, GWL_EXSTYLE, GetWindowLongPtrW(input_, GWL_EXSTYLE) & ~(WS_EX_LAYERED | WS_EX_TRANSPARENT));
        passThrough_ = false;
    }
    bool pop = std::any_of(cards_.begin(), cards_.end(), [](auto& c) { return c.popup; });
    if (g_cfg.oldIcons && (edit_ || pop)) SetTimer(input_, T_DISMISS, 60, nullptr);
    else KillTimer(input_, T_DISMISS);
    if (!g_cfg.oldIcons && menuOwner_) { SetWindowRgn(input_, nullptr, FALSE); return; }
    HRGN all = CreateRectRgn(0, 0, 0, 0);
    int r = (int)P(g_cfg.style.radius * 2.f);
    for (auto& c : cards_) if (c.gx >= 0 || c.popup) {
        HRGN one = CreateRoundRectRgn((int)c.x, (int)c.y, (int)(c.x + c.w) + 1, (int)(c.y + c.h) + 1, r, r);
        if (one) { CombineRgn(all, all, one, RGN_OR); DeleteObject(one); }
    }
    if (!all || !SetWindowRgn(input_, all, FALSE)) {
        if (all) DeleteObject(all);
        // 不能留下一个覆盖所有空白处的旧输入层。
        SetWindowLongPtrW(input_, GWL_EXSTYLE, GetWindowLongPtrW(input_, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT);
        passThrough_ = true;
    }
}

// ---- 玻璃 ----
void Desk::Style() {
    auto& c = g_gfx.comp;
    float r = P((float)g_cfg.style.radius);
    spread_ = P(26);
    auto nine = [&](const Bitmap32& b, float inset) { auto n = c.CreateNineGridBrush(); n.Source(g_gfx.Brush(b)); n.SetInsets(inset); return n; };
    rim_ = nine(MakeRim(k_, r, false), std::ceil(r));
    rimMask_ = nine(MakeRim(k_, r, true), std::ceil(r));
    shade_ = nine(MakeShade(r, (int)spread_, .25f), std::ceil(r) + spread_);
}
void Desk::MakeVisual(Card& d) {
    auto& c = g_gfx.comp;
    if (!d.popup) { d.w = Side(d.gw); d.h = Side(d.gh); }
    if (d.uid == gripUid_) { grip_ = nullptr; gripUid_ = -1; }
    d.root = c.CreateContainerVisual();
    d.root.Size({ d.w, d.h });
    d.root.CenterPoint({ d.w / 2, d.h / 2, 0 });
    d.shade = c.CreateSpriteVisual();
    d.pane = c.CreateContainerVisual();
    d.pane.Size({ d.w, d.h });
    d.fill = c.CreateSpriteVisual();
    d.fill.Size({ d.w, d.h });
    d.sheen = c.CreateSpriteVisual();
    d.sheen.Size({ d.w, d.h });
    d.pane.Children().InsertAtTop(d.fill);
    d.pane.Children().InsertAtTop(d.sheen);
    d.body = c.CreateContainerVisual();
    d.body.Size({ d.w, d.h });
    d.rim = c.CreateSpriteVisual(); d.glow = c.CreateSpriteVisual();
    d.rim.Size({ d.w, d.h }); d.glow.Size({ d.w, d.h });
    d.tools = c.CreateContainerVisual();
    d.tools.Size({ d.w, d.h });
    for (wuc::Visual v : { wuc::Visual(d.shade), wuc::Visual(d.pane), wuc::Visual(d.body), wuc::Visual(d.rim), wuc::Visual(d.glow), wuc::Visual(d.tools) }) d.root.Children().InsertAtTop(v);
    // 跟着鼠标走的光：玻璃面上一团很淡的光，边缘上一段很亮的光
    if (g_cfg.style.light) {
        auto beam = [&](float radius, BYTE a) {
            auto g = c.CreateRadialGradientBrush();
            g.MappingMode(wuc::CompositionMappingMode::Absolute);
            g.EllipseRadius({ radius * k_, radius * k_ });
            g.ColorStops().Append(c.CreateColorGradientStop(0, { a, 255, 255, 255 }));
            g.ColorStops().Append(c.CreateColorGradientStop(.45f, { (BYTE)(a * .32f), 255, 255, 255 }));
            g.ColorStops().Append(c.CreateColorGradientStop(1, { 0, 255, 255, 255 }));
            g.StartAnimation(L"EllipseCenter", g_gfx.Expr(L"Vector2(l.X-c.Offset.X,l.Y-c.Offset.Y)", { { L"l", light_ }, { L"c", d.root } }));
            return g;
        };
        auto on = g_gfx.Expr(L"l.On", { { L"l", light_ } });
        d.sheen.Brush(beam(236, 44));
        d.sheen.StartAnimation(L"Opacity", on);
        d.mask = c.CreateMaskBrush();
        d.mask.Source(beam(300, 255));
        d.glow.Brush(d.mask);
        d.glow.StartAnimation(L"Opacity", on);
    } else d.mask = nullptr;
    Judge(d);
    Glaze(d);
    (d.popup ? top_ : layer_).Children().InsertAtTop(d.root);
    Fill(d);
    Tools(d);
}
void Desk::Glaze(Card& d) {                           // 玻璃本身：通透、模糊、圆角、亮边都在这里
    auto& c = g_gfx.comp;
    auto& s = g_cfg.style;
    As as(*this, d);
    float r = P((float)s.radius), t = s.clear / 100.f;
    auto clip = c.CreateRectangleClip(0, 0, d.w, d.h);
    float2 rr{ r, r };
    clip.TopLeftRadius(rr); clip.TopRightRadius(rr); clip.BottomLeftRadius(rr); clip.BottomRightRadius(rr);
    d.pane.Clip(clip);
    d.clip = clip; d.behind = nullptr;
    if (look_.solid) d.fill.Brush(c.CreateColorBrush(day_ ? winrt::Windows::UI::Color{ 240, 244, 245, 248 } : winrt::Windows::UI::Color{ 235, 34, 35, 40 }));
    else if (!g_gfx.dc) d.fill.Brush(c.CreateColorBrush(day_ ? winrt::Windows::UI::Color{ 170, 250, 250, 252 } : winrt::Windows::UI::Color{ 110, 20, 21, 26 }));
    else {
        auto vs = c.CreateVisualSurface();
        vs.SourceVisual(scene_);
        vs.SourceSize({ d.w, d.h });
        vs.StartAnimation(L"SourceOffset", g_gfx.Expr(L"Vector2(c.Offset.X,c.Offset.Y)", { { L"c", d.root } }));   // 卡片走到哪，就透出哪里的壁纸
        d.behind = vs;
        auto raw = c.CreateSurfaceBrush(vs);
        raw.Stretch(wuc::CompositionStretch::Fill);
        float blur = std::max(d.popup ? 22.f : 0.f, (float)s.blur) * k_, gain = day_ ? .22f + .42f * t : .28f + .46f * t, lift = day_ ? .76f - .44f * t : .06f * (1 - t);
        if (d.popup) { gain = std::min(gain, day_ ? .34f : .46f); lift = day_ ? .60f : .04f; }
        // 字不发光，靠玻璃自己托住：黑字背后太暗就让玻璃白一点，白字背后太亮就让它暗一点，刚好够看清为止
        if (day_) { lift += std::max(0.f, .56f - (d.lo * gain + lift)); gain = std::min(gain, .97f - lift); }
        else if (d.hi > 0) gain = std::max(.42f, std::min(gain, (.50f - lift) / d.hi));
        d.fill.Brush(Soften(raw, blur, 1.3f, gain, lift));
    }
    d.rim.Brush(rim_);
    d.rim.Opacity(std::min(1.f, s.rim / 100.f));
    if (d.mask) d.mask.Mask(rimMask_);
    d.shade.Offset({ -spread_, -spread_, 0 });
    d.shade.Size({ d.w + 2 * spread_, d.h + 2 * spread_ });
    d.shade.Brush(shade_);
    d.shade.Opacity(day_ ? .67f : 1.f);
}
void Desk::Tint() {
    Style();
    for (auto& c : cards_) Glaze(c);
    Region();
}
void Desk::Rebuild() {
    if (selecting_) EndSelection(false, {});
    ClosePopup();
    if (!map_.empty()) TakeMap(map_);
    float k = k_; int cols = cols_;
    Metrics();
    if (k != k_) {
        ++gen_;
        if (iconWorker_.joinable()) { iconWorker_.request_stop(); iconWorker_.join(); }
        iconsBusy_ = false;
        readyIcons_.clear();
        for (auto& f : files_) { f.second.icon = nullptr; f.second.asked = false; }
    }
    Apply(logic::Refit(Slots(), cols, cols_, rows_));
    Squeeze();
    Style();
    pull_.side = 0; grip_ = nullptr; gripUid_ = -1;
    zones_.clear(); hot_ = hotCell_ = hotCard_ = press_ = -1;
    layer_.Children().RemoveAll();
    for (auto& c : cards_) MakeVisual(c);
    ghost_ = nullptr;
    WaveInk();
    Layout(false);
    if (edit_) for (auto& c : cards_) Jiggle(c);
    LoadIcons();
}

void Desk::Fill(int uid) { if (auto* c = At(uid)) Fill(*c); }
void Desk::Fill(Card& c) {
    As as(*this, c);
    c.body.Children().RemoveAll();
    if (hot_ >= 0 && hot_ < (int)zones_.size() && zones_[hot_].uid == c.uid) hot_ = -1;
    int keep = hot_ >= 0 ? zones_[hot_].id : 0, ku = hot_ >= 0 ? zones_[hot_].uid : -1;
    std::erase_if(zones_, [&](Zone& z) { return z.uid == c.uid && z.id > 0; });
    hot_ = -1;
    c.w0 = c.w; c.h0 = c.h; c.tail = nullptr;
    c.body.Scale({ 1, 1, 1 }); c.body.Offset({ 0, 0, 0 });
    c.zoom = c.kind == Boxes || c.kind == Todo ? 1.f : c.w / P(c.gw > c.gh ? kWide : kUnit);       // 组件只有方的和长的两种画法，拉大就整个放大
    const float k = k_;
    k_ *= c.zoom;
    if (ku >= 0) for (int i = 0; i < (int)zones_.size(); i++) if (zones_[i].uid == ku && zones_[i].id == keep) hot_ = i;
    switch (c.kind) {
    case Clock: FillClock(c); break;
    case Calendar: FillCalendar(c); break;
    case Boxes: FillBox(c); if (!boxSelection_.empty()) MarkBoxSelection(); break;
    case Music: FillMusic(c); break;
    case Perf: FillPerf(c); break;
    case Todo: FillTodo(c); break;
    case Focus: FillFocus(c); break;
    case Count: FillCount(c); break;
    default: break;
    }
    k_ = k;
}

// ---- 调整模式：卡片轻轻晃，左上角可以拿掉，右下角可以换大小 ----
void Desk::Tools(Card& c) {
    c.tools.Children().RemoveAll();
    std::erase_if(zones_, [&](Zone& z) { return z.uid == c.uid && z.id < 0; });
    hot_ = -1;
    if (!edit_ || c.popup) return;
    auto badge = [&](int id, const wchar_t* g, float x, float y) {
        const float d = 34;
        auto b = MakeRound((int)P(d), (int)P(d), P(d) / 2, 0xF2F4F5F7), t = MakeText(g, 13 * k_, FW_BOLD, 0xFF23262B, 100, kIcons);
        Blit(b, t, (b.w - t.w) / 2, (b.h - t.h) / 2);
        auto v = Put(c.tools, MakeHalo(b, (int)P(6), .5f), P(x - d / 2) - P(6), P(y - d / 2) - P(6));
        v.CenterPoint({ v.Size().x / 2, v.Size().y / 2, 0 });
        if (look_.animate) { v.Scale({ 0, 0, 1 }); g_gfx.Spring(v, L"Scale.X", 1, .6f, 50); g_gfx.Spring(v, L"Scale.Y", 1, .6f, 50); }
        zones_.push_back({ c.uid, id, { (LONG)P(x - d / 2 - 4), (LONG)P(y - d / 2 - 4), (LONG)P(x + d / 2 + 4), (LONG)P(y + d / 2 + 4) } });
    };
    badge(Z_CLOSE, L"\xE738", 24, 24);
    if (Sizes(c.kind).size() > 1) badge(Z_SIZE, L"\xE740", c.w / k_ - 24, c.h / k_ - 24);
}
void Desk::Jiggle(Card& c) {
    if (!edit_ || !look_.animate) { g_gfx.Spring(c.root, L"RotationAngleInDegrees", 0, .6f, 50); return; }
    float a = (c.uid & 1 ? .8f : -.8f) * kUnit / std::max(c.w, c.h) * k_;
    auto k = g_gfx.comp.CreateScalarKeyFrameAnimation();
    k.InsertKeyFrame(0, a); k.InsertKeyFrame(.5f, -a); k.InsertKeyFrame(1, a);
    k.Duration(Ms(300 + c.uid * 37 % 90));
    k.IterationBehavior(wuc::AnimationIterationBehavior::Forever);
    c.root.StartAnimation(L"RotationAngleInDegrees", k);
}
void Desk::SetEdit(bool on) {
    if (edit_ == on) return;
    if (selecting_) EndSelection(false, {});
    ClearBoxSelection();
    selected_.clear(); anchor_.clear(); MarkSelection();
    ClosePopup();
    edit_ = on;
    for (auto& c : cards_) { Tools(c); Jiggle(c); }
    Region();
    Changed();
}
void Desk::Ghost(bool on, float x, float y, float w, float h) {        // 落点提示：一个淡淡的空位
    if (!on) { if (ghost_) g_gfx.Fade(ghost_, 0, 160); return; }
    if (!ghost_) {
        ghost_ = g_gfx.comp.CreateSpriteVisual();
        ghost_.Opacity(0);
        float r = P((float)g_cfg.style.radius);
        auto n = g_gfx.comp.CreateNineGridBrush();
        auto b = MakeRound(2 * (int)std::ceil(r) + 2, 2 * (int)std::ceil(r) + 2, r, 0x38FFFFFF);
        Blit(b, MakeRim(k_, r, true), 0, 0);
        n.Source(g_gfx.Brush(b)); n.SetInsets(std::ceil(r));
        ghost_.Brush(n);
        layer_.Children().InsertAtBottom(ghost_);
    }
    ghost_.Offset({ x, y, 0 }); ghost_.Size({ w, h });
    g_gfx.Fade(ghost_, .55f, 120);
}

// ---- 增减卡片 ----
void Desk::Add(int uid, int size) {
    if (At(uid)) return;
    int kind = uid >= BOX ? Boxes : uid;
    if (size < 0) size = kind == Focus || kind == Count ? S : M;
    auto v = Slots();
    SIZE z = Cells(size);
    auto& c = NewCard(uid, z.cx, z.cy);
    logic::Slot s{ uid, uid == Music || uid == Perf || uid == Todo || uid >= Focus ? cols_ : 0, 0, c.gw, c.gh };
    if (!logic::Nearest(v, s, cols_, rows_) && c.gw > 2) { s.w = kind == Todo ? 3 : 2; s.h = 2; s.x = s.y = 0; logic::Nearest(v, s, cols_, rows_); }
    Apply({ s });
    MakeVisual(c);
    Layout(false, -1);
    if (look_.animate) { c.root.Scale({ .6f, .6f, 1 }); for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c.root, n, 1, .62f, 55); c.root.Opacity(0); g_gfx.Fade(c.root, 1, 180); }
    Jiggle(c);
    SavePlaces(uid >= BOX);
    Changed();
}
void Desk::Remove(int uid) {
    auto* c = At(uid);
    if (!c) return;
    if (c->kind == Focus) { focus_.Reset(g_cfg.focusMin); KillTimer(input_, T_FOCUS); SetVisible(visible_); }
    layer_.Children().Remove(c->root);
    std::erase_if(zones_, [&](Zone& z) { return z.uid == uid; });
    hot_ = hotCell_ = hotCard_ = press_ = -1;
    if (uid == Focus) focusText_ = nullptr;
    if (uid == Music) tNow_ = tLeft_ = nullptr;
    cards_.remove_if([&](Card& x) { return x.uid == uid; });
    Layout(true);
    SavePlaces(uid >= BOX);
    Changed();
}
void Desk::Resize(int uid, int size) {
    auto* c = At(uid);
    if (!c) return;
    SIZE z = Cells(size);
    if (c->gw == z.cx && c->gh == z.cy) return;
    logic::Slot s{ uid, std::max(0, c->gx), std::max(0, c->gy), z.cx, z.cy };
    if (c->gx + c->gw == cols_) s.x = cols_ - s.w;             // 贴着右边的，变小以后仍贴着右边
    auto before = Slots();
    auto after = logic::Arrange(before, s, cols_, rows_);
    if (s.w > cols_ || s.h > rows_ || logic::Lost(before, after)) {
        if (onNotify) onNotify(L"\xE946", L"空间不足，已保留原来的大小", 0xFFFFD166);
        Changed();
        return;
    }
    Apply(after);
    Reshape(*c);
}
void Desk::Reshape(Card& c) {                          // 从现在的样子变到新格子的样子
    float x = c.x, y = c.y, w = c.w, h = c.h;
    layer_.Children().Remove(c.root);
    MakeVisual(c);
    c.root.Offset({ x + (w - c.w) / 2, y + (h - c.h) / 2, 0 });
    if (look_.animate) { c.root.Scale({ w / c.w, h / c.h, 1 }); for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c.root, n, 1, .74f, 55); }
    Jiggle(c);
    Layout(true);
    SavePlaces();
    Changed();
}

// ---- 拉边缘改大小：玻璃跟着手走，松手后对齐到最近的半格 ----
static vector<SIZE> Shapes(int kind) {                 // 组件的版式是固定的，拉大是整个放大；收纳盒和待办随便拉
    if (kind == Desk::Focus || kind == Desk::Count) return { { 2, 2 }, { 3, 3 }, { 4, 4 } };
    return { { 2, 2 }, { 3, 3 }, { 4, 4 }, { 4, 2 }, { 6, 3 }, { 8, 4 } };
}
int Desk::EdgeAt(POINT p, int* uid) {
    if (lift_.on || drag_ || (g_cfg.style.lock && !edit_)) return 0;
    if (std::any_of(cards_.begin(), cards_.end(), [](auto& c) { return c.popup; })) return 0;
    const float out = P(kOut), in = P(remote_ ? 14.f : 8.f), reach = P(remote_ ? 34.f : 26.f);      // 缩小版桌面上抓的范围放宽一些
    for (auto i = cards_.rbegin(); i != cards_.rend(); ++i) {
        auto& c = *i;
        if (c.gx < 0) continue;
        float l = p.x - c.x, t = p.y - c.y, r = c.w - l, b = c.h - t;
        if (std::min({ l, t, r, b }) < -out) continue;
        if (edit_ && ZoneAt(&c, p) >= 0) return 0;
        int s = (l < in ? 1 : r < in ? 2 : 0) | (t < in ? 4 : b < in ? 8 : 0);
        if (s == 1 || s == 2) s |= t < reach ? 4 : b < reach ? 8 : 0;
        else if (s == 4 || s == 8) s |= l < reach ? 1 : r < reach ? 2 : 0;
        else if (!s && r < reach * .7f && b < reach * .7f) s = 2 | 8;
        if (s) *uid = c.uid;
        return s;
    }
    return 0;
}
LPCWSTR Desk::Cursor(POINT p, bool remote) {
    bool keep = remote_; int u;
    remote_ = remote;
    int s = pull_.side ? pull_.side : EdgeAt(p, &u);
    remote_ = keep;
    return !s ? IDC_ARROW : s == 1 || s == 2 ? IDC_SIZEWE : s == 4 || s == 8 ? IDC_SIZENS : s == (1 | 4) || s == (2 | 8) ? IDC_SIZENWSE : IDC_SIZENESW;
}
static Bitmap32 Arc(int n, float ra, float th, int side, uint32_t argb) {      // 贴着圆角的一小段弧
    Bitmap32 o{ n, n, vector<uint32_t>((size_t)n * n) };
    const float mid = logic::kPi / 4, half = .52f;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float fx = side & 2 ? x + .5f : n - x - .5f, fy = side & 8 ? y + .5f : n - y - .5f, a = std::clamp(std::atan2(fy, fx), mid - half, mid + half);
        float k = std::clamp(.5f - (std::hypot(fx - ra * std::cos(a), fy - ra * std::sin(a)) - th / 2), 0.f, 1.f) * (argb >> 24) / 255.f;
        uint32_t q = (uint32_t)(255 * k + .5f) << 24;
        for (int s = 0; s < 24; s += 8) q |= (uint32_t)(((argb >> s) & 255) * k + .5f) << s;
        o.px[(size_t)y * n + x] = q;
    }
    return o;
}
void Desk::Grip(int uid, int side) {                   // 提示可以拉：平时右下角一段淡淡的弧，摸到哪条边哪条边亮
    if (uid == gripUid_ && side == gripSide_) return;
    if (grip_ && grip_.Parent()) grip_.Parent().Children().Remove(grip_);
    grip_ = nullptr; gripUid_ = -1;
    auto* c = At(uid);
    if (!c) return;
    int s = side ? side : 2 | 8;
    uint32_t ink = c->day ? 0xB014171C : 0xF0FFFFFF;
    Bitmap32 b;
    if ((s & 3) && (s & 12)) { float r = std::max(P((float)g_cfg.style.radius), P(18)); b = Arc((int)std::ceil(r), r - P(7), P(4), s, ink); }
    else b = s & 3 ? MakeRound((int)P(4), (int)P(40), P(2), ink) : MakeRound((int)P(40), (int)P(4), P(2), ink);
    grip_ = Put(c->root, b, 0, 0);
    gripUid_ = uid; gripSide_ = side;
    grip_.Opacity(0);
    g_gfx.Fade(grip_, side ? 1.f : .38f, 120);
    PlaceGrip(*c);
}
void Desk::PlaceGrip(Card& c) {
    if (!grip_ || gripUid_ != c.uid) return;
    int s = gripSide_ ? gripSide_ : 2 | 8;
    float w = grip_.Size().x, h = grip_.Size().y, in = (s & 3) && (s & 12) ? 0.f : P(4);
    grip_.Offset({ s & 1 ? in : s & 2 ? c.w - w - in : std::round((c.w - w) / 2), s & 4 ? in : s & 8 ? c.h - h - in : std::round((c.h - h) / 2), 0 });
}
void Desk::Stretch(Card& c, float w, float h) {
    c.w = w; c.h = h;
    c.root.CenterPoint({ w / 2, h / 2, 0 });
    for (wuc::Visual v : { wuc::Visual(c.root), wuc::Visual(c.pane), wuc::Visual(c.fill), wuc::Visual(c.sheen), wuc::Visual(c.body), wuc::Visual(c.rim), wuc::Visual(c.glow), wuc::Visual(c.tools) }) v.Size({ w, h });
    c.shade.Size({ w + 2 * spread_, h + 2 * spread_ });
    c.clip.Right(w); c.clip.Bottom(h);
    if (c.behind) c.behind.SourceSize({ w, h });
    PlaceGrip(c);
    if (c.kind == Todo) return;
    if (c.kind != Boxes || !c.grid) {                  // 版式固定的内容：整个跟着放大
        float k = std::min(w / c.w0, h / c.h0);
        c.body.Scale({ k, k, 1 });
        c.body.Offset({ (w - c.w0 * k) / 2, (h - c.h0 * k) / 2, 0 });
        return;
    }
    c.view.Size({ w, h - P(kGridY + 5) });
    if (c.tail) c.tail.Offset({ w - c.w0, 0, 0 });
    c.thumb.Offset({ w - P(9), c.thumb.Offset().y, 0 });
    Flow(c, true);
    Scroll(c, c.scroll);
}
void Desk::SizeTo(POINT p) {
    auto* c = At(press_);
    if (!c) { pull_.side = 0; return; }
    auto& q = pull_;
    const bool loose = c->kind == Boxes || c->kind == Todo;
    const int least = c->kind == Todo ? 3 : 2;
    const float step = Half(), mw = Side(least), mh = Side(2), x1 = x0_ + cols_ * step - P(kGap), y1 = y0_ + rows_ * step - P(kGap);
    float l = q.x, t = q.y, r = l + q.w, b = t + q.h, dx = (float)p.x - q.p.x, dy = (float)p.y - q.p.y;
    if (q.side & 1) l = std::max(x0_, std::min(l + dx, r - mw));
    if (q.side & 2) r = std::min(x1, std::max(r + dx, l + mw));
    if (q.side & 4) t = std::max(y0_, std::min(t + dy, b - mh));
    if (q.side & 8) b = std::min(y1, std::max(b + dy, t + mh));
    const float w = r - l, h = b - t;
    logic::Slot s = q.s;
    if (loose) { s.w = std::clamp((int)std::round((w + P(kGap)) / step), least, cols_); s.h = std::clamp((int)std::round((h + P(kGap)) / step), 2, rows_); }
    else {
        float best = 1e9f;
        for (auto z : Shapes(c->kind)) {
            float d = std::abs(Side(z.cx) - w) + std::abs(Side(z.cy) - h);
            if (z.cx <= cols_ && z.cy <= rows_ && d < best) { best = d; s.w = z.cx; s.h = z.cy; }
        }
    }
    if (q.side & 1) s.x = q.s.x + q.s.w - s.w;
    if (q.side & 4) s.y = q.s.y + q.s.h - s.h;
    s.x = std::clamp(s.x, 0, cols_ - s.w); s.y = std::clamp(s.y, 0, rows_ - s.h);
    if (s.x != q.now.x || s.y != q.now.y || s.w != q.now.w || s.h != q.now.h) {
        auto v = logic::Arrange(base_, s, cols_, rows_);
        if (!logic::Lost(base_, v)) {                  // 桌面满了、会把别的卡片挤没时，停在上一个大小
            bool mini = c->size == S, wide = c->gw > c->gh;
            Apply(v);
            q.now = s;
            Layout(true, c->uid);
            Ghost(true, c->x, c->y, Side(s.w), Side(s.h));
            c->w = loose ? w : Side(s.w); c->h = loose ? h : Side(s.h);
            if (c->kind == Boxes ? mini != (c->size == S) : c->kind == Todo || wide != (c->gw > c->gh)) Fill(*c);
        }
    }
    for (auto n : { L"Offset", L"Offset.X", L"Offset.Y" }) c->root.StopAnimation(n);
    c->x = l; c->y = t;
    c->root.Offset({ l, t, 0 });
    Stretch(*c, w, h);
}
void Desk::SizeEnd() {
    pull_.side = 0;
    Ghost(false);
    if (auto* c = At(pull_.s.id)) Reshape(*c);
}
int Desk::NewBox(const wstring& name, int gx, int gy) {
    int id = 0;
    for (auto& b : g_cfg.boxes) id = std::max(id, b.id + 1);
    g_cfg.boxes.push_back({ id, name });
    if (g_cfg.boxes.size() == 1) g_cfg.inbox = id;
    int uid = BOX + id;
    if (gx < 0) { Add(uid, S); return id; }
    auto& c = NewCard(uid, 2, 2);
    c.gx = gx; c.gy = gy;
    MakeVisual(c);
    Layout(false);
    if (look_.animate) { c.root.Scale({ .6f, .6f, 1 }); for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c.root, n, 1, .62f, 55); }
    Jiggle(c);
    SavePlaces(true);
    Changed();
    return id;
}
void Desk::DeleteBox(int id) {                         // 只删盒子，里面的东西挪到“收新东西”的那个盒子里
    if (g_cfg.boxes.size() <= 1 || !g_cfg.FindBox(id)) return;
    ClosePopup();
    auto items = g_cfg.FindBox(id)->items;
    std::erase_if(g_cfg.boxes, [&](auto& b) { return b.id == id; });
    if (!g_cfg.FindBox(g_cfg.inbox)) g_cfg.inbox = g_cfg.boxes.back().id;
    if (auto* b = g_cfg.FindBox(g_cfg.inbox)) b->items.insert(b->items.end(), items.begin(), items.end());
    if (At(BOX + id)) Remove(BOX + id);
    else g_cfg.SaveBoxes();
    FillBoxes(g_cfg.inbox);
    Changed();
}
void Desk::Reset() {
    const auto& boxes = g_cfg.boxes;
    ClosePopup();
    auto previous = std::move(g_cfg.places);
    g_cfg.places.clear();
    g_cfg.cards.clear();
    for (int k : { Clock, Calendar, Music, Perf, Todo }) g_cfg.cards.push_back({ k, 4, 2 });
    for (int k : { Focus, Count }) g_cfg.cards.push_back({ k, 2, 2 });
    for (auto& b : boxes) g_cfg.cards.push_back({ BOX + b.id, b.id == logic::Study || b.id == logic::Docs || b.id >= logic::BoxCount ? 2 : 4, 2 });
    LoadPlaces();
    g_cfg.places = std::move(previous);             // 只重置当前屏幕的摆法
    Rebuild();
    SavePlaces();
    Changed();
}
void Desk::RefreshItems() {
    if (lift_.on || press_ >= 0 || selecting_ || desktop::Busy()) { SetTimer(input_, T_SCAN, 250, nullptr); return; }
    if (!iconsBusy_) for (auto& [path, file] : files_) if (!file.icon) file.asked = false;
    std::map<int, vector<wstring>> old;
    for (auto& b : g_cfg.boxes) old[b.id] = Shown(b.id);
    Scan();
    for (auto& [id, was] : old) if (Shown(id) != was) FillBoxes(id);
    DrawSurface();
    if (!boxSelection_.empty()) {
        Selection present;
        for (auto& b : g_cfg.boxes) for (auto& path : b.items)
            if (boxSelection_.contains(path) && !files_[path].gone) present.insert(path);
        boxSelection_ = std::move(present);
        SyncFileFocus(); MarkBoxSelection();
    }
    if (!rename_.empty()) PostMessageW(input_, desktop::edit, 0, 0);
    Changed();
}

// ---- 收纳盒：桌面上的图标分开放。文件本身一个都不动 ----
static wstring Tidy(const wstring& n, bool fold, wstring* ext) {
    auto dot = n.rfind(L'.');
    *ext = fold || dot == wstring::npos ? L"" : logic::Lower(n.substr(dot));
    wstring r = *ext == L".lnk" || *ext == L".url" || *ext == L".exe" ? n.substr(0, dot) : n;
    for (wstring x : { L" - 快捷方式", L".exe" }) if (r.size() > x.size() && r.ends_with(x)) r.resize(r.size() - x.size());
    return r;
}
void Desk::Scan(bool initial) {
    // 只在全新桌面上猜分类。即使目录掉线、文件暂时隐藏或扫描不完整，也不能删掉旧入口。
    std::set<wstring, PathLess> known;
    for (auto& item : g_cfg.loose) known.insert(item.path);
    for (auto& b : g_cfg.boxes) for (const auto& p : b.items) {
        known.insert(p);
        if (files_[p].name.empty()) {
            wstring ext;
            files_[p].name = Tidy(p.substr(p.rfind(L'\\') + 1), false, &ext);
        }
    }
    std::map<wstring, int, PathLess> found;
    auto created = desktop::TakeCreated();
    auto edit = desktop::TakeEdit();
    std::set<wstring, PathLess> fresh(created.begin(), created.end()), seen;
    auto readId = [](File& file, const wstring& path) {
        HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileInformationByHandle(h, &info)) {
            file.identity = (ULONGLONG(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
            file.volume = info.dwVolumeSerialNumber;
        }
        CloseHandle(h);
    };
    for (auto& id : { FOLDERID_Desktop, FOLDERID_PublicDesktop }) {
        PWSTR p = nullptr;
        if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p))) continue;
        wstring dir = wstring(p) + L"\\";
        CoTaskMemFree(p);
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileW((dir + L"*").c_str(), &f);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            wstring n = f.cFileName, ext;
            if (n == L"." || n == L".." || (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
            bool fold = f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            wstring name = Tidy(n, fold, &ext);
            wstring path = dir + n;
            auto old = known.find(path);
            if (n[0] == L'.' && old == known.end() && !fresh.contains(path)) continue;
            seen.insert(path);
            auto& file = files_[path];
            file.name = name; file.folder = fold;
            file.bytes = (ULONGLONG(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
            file.modified = (ULONGLONG(f.ftLastWriteTime.dwHighDateTime) << 32) | f.ftLastWriteTime.dwLowDateTime;
            if (!file.identity || file.gone || old == known.end()) readId(file, path);
            if (file.gone) { file.asked = false; file.icon = nullptr; }
            file.gone = false;
            if (old == known.end()) found.emplace(path, initial ? logic::BoxOf(name, ext, fold) : -1);
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    bool dirty = false, looseDirty = false;
    // 文件确实没了就先不显示，位置留着，回来还在原处。读不到目录、硬盘拔掉时查出来是别的错误，照常显示。
    vector<wstring> lost;
    for (auto& p : known) {
        auto& f = files_[p];
        if (seen.contains(p)) continue;
        bool gone = GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
        if (gone && !f.gone) lost.push_back(p);
        f.gone = gone;
    }
    // 用卷号、文件 ID 和父目录确认外部改名。不能让恰好新出现的同类型文件顶替个人入口。
    for (const auto& old : lost) {
        const auto& file = files_[old];
        if (!file.identity) continue;
        auto match = found.end();
        for (auto it = found.begin(); it != found.end(); ++it) {
            auto& p = it->first;
            const auto& other = files_[p];
            if (fresh.contains(p) || other.volume != file.volume || other.identity != file.identity ||
                old.substr(0, old.rfind(L'\\')) != p.substr(0, p.rfind(L'\\'))) continue;
            if (match != found.end()) { match = found.end(); break; }
            match = it;
        }
        if (match == found.end()) continue;
        for (auto& b : g_cfg.boxes) for (auto& p : b.items) if (p == old) { p = match->first; dirty = true; }
        for (auto& f : g_cfg.loose) if (f.path == old) { f.path = match->first; looseDirty = true; }
        found.erase(match);
    }
    if (std::erase_if(g_cfg.loose, [&](const auto& x) { return files_[x.path].gone; })) looseDirty = true;
    const bool pasted = pasteUntil_ && GetTickCount64() <= pasteUntil_;
    for (auto& [p, k] : found) {
        bool madeHere = fresh.contains(p);
        auto* to = initial ? g_cfg.FindBox(k) : (madeHere || pasted) ? g_cfg.FindBox(targetBox_) :
            g_cfg.view.collect && !g_cfg.oldIcons && !pasted ? g_cfg.FindBox(g_cfg.inbox) : nullptr;
        if (initial && !to) to = g_cfg.FindBox(g_cfg.inbox);
        if (initial && !to && !g_cfg.boxes.empty()) to = &g_cfg.boxes[0];
        if (to) { to->items.push_back(p); dirty = true; continue; }
        Config::Loose f{ p };
        if (madeHere || pasted) {
            if (requested_.x >= 0) {
                f.x = std::clamp(MulDiv(requested_.x, 10000, W_), 0, 10000);
                f.y = std::clamp(MulDiv(requested_.y, 10000, H_), 0, 10000);
            }
            g_cfg.view.show = true;
            selected_.insert(p); anchor_ = p;
        }
        g_cfg.loose.push_back(std::move(f)); looseDirty = true;
    }
    if (!found.empty() && pasted) { pasteUntil_ = 0; targetBox_ = -1; }
    if (!created.empty()) targetBox_ = -1;
    if (!edit.empty() && (menuOwner_ || boxOwner_) && seen.contains(edit)) rename_ = edit;
    if (initial) g_cfg.made = true;
    if (dirty || initial) g_cfg.SaveBoxes(initial, looseDirty);
    else if (looseDirty) g_cfg.SaveSurface();
    LoadIcons();
    if (!created.empty() && onNotify) {
        const auto& path = created.back();
        for (auto& b : g_cfg.boxes) if (std::any_of(b.items.begin(), b.items.end(),
            [&](const auto& p) { return !_wcsicmp(p.c_str(), path.c_str()); })) {
            onNotify(L"\xE73E", L"已在桌面创建，入口在「" + b.name + L"」", 0xFF7ED6AE);
            break;
        }
    }
}
vector<wstring> Desk::Shown(int box) {
    vector<wstring> v;
    if (auto* b = g_cfg.FindBox(box)) for (auto& p : b->items) if (!files_[p].gone) v.push_back(p);
    return v;
}
vector<AppInfo> Desk::SearchItems() const {
    vector<AppInfo> out;
    auto add = [&](const wstring& path) {
        auto f = files_.find(path);
        if (f == files_.end() || f->second.gone) return;
        AppInfo a;
        a.exe = path;
        a.name = f->second.name.empty() ? path.substr(path.rfind(L'\\') + 1) : f->second.name;
        out.push_back(std::move(a));
    };
    for (auto& b : g_cfg.boxes) for (auto& p : b.items) add(p);
    for (auto& p : g_cfg.loose) add(p.path);
    return out;
}
void Desk::LoadIcons() {                               // 图标一个一个在后台慢慢读，界面不用等
    if (iconsBusy_) return;
    vector<wstring> need;
    if (!g_cfg.oldIcons) for (auto& x : g_cfg.loose)
        if (auto& f = files_[x.path]; !f.asked && !f.gone) { f.asked = true; need.push_back(x.path); }
    for (auto& b : g_cfg.boxes) for (auto& p : b.items) if (auto& f = files_[p]; !f.asked && !f.gone) { f.asked = true; need.push_back(p); }
    if (need.empty()) return;
    iconsBusy_ = true;
    try {
        iconWorker_ = std::jthread([this, g = gen_, px = std::clamp((int)P(50), 8, 512), need = std::move(need), h = input_](std::stop_token stop) {
            try {
                iconhelper::Load(need, px, stop, [&](const wstring& p, Bitmap32&& b) {
                    std::lock_guard guard(imageLock_);
                    readyIcons_.emplace_back(p, std::move(b));
                    if (readyIcons_.size() == 1) PostMessageW(h, WM_ICON, g, 0);
                });
            } catch (...) {}
            if (!stop.stop_requested()) PostMessageW(h, WM_ICON, g, 1);
        });
    } catch (...) { iconsBusy_ = false; }
}
void Desk::Refill(Card& c) {                           // 重画内容，滚到哪里还在哪里
    float at = c.scroll;
    Fill(c);
    c.scroll = 0;
    if (at > 0 && c.grid) { c.scroll = std::min(at, c.maxScroll); c.grid.Offset({ 0, -P(c.scroll), 0 }); Scroll(c, c.scroll); }
}
void Desk::FillBoxes(int id) { for (auto& c : cards_) if (c.kind == Boxes && c.box == id) Refill(c); }

Desk::Shelf Desk::ShelfOf(Card& c) {                   // 这么大的盒子，一行几个、每格多宽多高
    float w = c.w / k_, h = c.h / k_;
    int n = logic::BoxCols(w), r = c.popup ? std::max(1, (int)std::round((h - kGridY - 10) / 74)) : logic::BoxRows(h);
    return { n, (w - 2 * kPadL) / n, (h - kGridY - (c.popup ? 10 : 5)) / r };
}
void Desk::FillBox(Card& c) {
    auto& cp = g_gfx.comp;
    auto* b = g_cfg.FindBox(c.box);
    c.cells.clear(); c.grid = nullptr; c.thumb = nullptr; c.view = nullptr;
    if (!b) return;
    auto items = Shown(c.box);
    int n = (int)items.size();
    if (c.size == S && !c.popup) {                      // 小号：像手机上的文件夹，点一下展开
        const float d = 38, gap = 12, x0 = (kUnit - 3 * d - 2 * gap) / 2;
        for (int i = 0; i < std::min(9, n); i++) {
            Cell q{ items[i] };
            q.v = cp.CreateContainerVisual();
            q.v.Offset({ P(x0 + i % 3 * (d + gap)), P(18 + i / 3 * (d + gap - 4)), 0 });
            auto pos = q.v.Offset();
            q.bounds = { (LONG)pos.x, (LONG)pos.y, (LONG)(pos.x + P(d)), (LONG)(pos.y + P(d)) };
            q.icon = cp.CreateSpriteVisual();
            q.icon.Size({ P(d), P(d) });
            if (auto& f = files_[q.path]; f.icon) q.icon.Brush(f.icon);
            q.v.Children().InsertAtTop(q.icon);
            c.body.Children().InsertAtTop(q.v);
            c.cells.push_back(q);
        }
        if (!n) Text(c.body, L"把图标拖进来", 13, FW_NORMAL, Ink(178), kUnit / 2, 84, 1);
        Text(c.body, b->name, 14, FW_SEMIBOLD, Ink(), kUnit / 2, 170, 1, 170);
        return;
    }
    float w = c.w / k_, h = c.h / k_;
    Text(c.body, b->name, 14.5f, FW_SEMIBOLD, Ink(), 22, 25, 0, std::min(240.f, w - 92));
    float tw = textW_ / k_;
    if (n) Text(c.body, std::to_wstring(n), 12, FW_NORMAL, Ink(165), 30 + tw, 25, 0, 60, kNum);
    zones_.push_back({ c.uid, Z_TITLE, { 0, 0, (LONG)P(34 + tw), (LONG)P(kGridY - 4) } });
    if (!c.popup) {                                     // 靠右的东西单独放一层，拉大小时跟着右边走
        auto body = c.body;
        c.tail = cp.CreateContainerVisual();
        body.Children().InsertAtTop(c.tail);
        c.body = c.tail;
        Icon(c, Z_OPEN, L"\xE740", w - 28, 25, 12, 28, Ink(190));
        c.body = body;
    }
    auto view = cp.CreateContainerVisual();
    view.Offset({ 0, P(kGridY), 0 });
    view.Size({ c.w, c.h - P(kGridY + 5) });
    view.Clip(cp.CreateInsetClip());
    c.view = view;
    c.grid = cp.CreateContainerVisual();
    c.grid.Size({ c.w, c.h });
    view.Children().InsertAtTop(c.grid);
    c.body.Children().InsertAtTop(view);
    c.thumb = Put(c.body, MakeRound((int)P(4), (int)P(34), P(2), Ink(120)), c.w - P(9), P(kGridY + 4));
    float rh = ShelfOf(c).rh, ic = g_cfg.style.names ? 42.f : 50.f;
    if (!n) Text(c.grid, L"空的，把图标拖进来", 13, FW_NORMAL, Ink(178), w / 2, (h - kGridY) / 2 - 8, 1);
    for (auto& p : items) {
        Cell q{ p };
        auto& f = files_[p];
        q.v = cp.CreateContainerVisual();
        q.v.Size({ P(kCellW), P(rh) });
        q.v.CenterPoint({ P(kCellW / 2), P(3 + ic / 2), 0 });
        q.icon = cp.CreateSpriteVisual();
        q.icon.Size({ P(ic), P(ic) });
        q.icon.Offset({ P((kCellW - ic) / 2), P(g_cfg.style.names ? 3.f : (rh - ic) / 2), 0 });
        if (f.icon) q.icon.Brush(f.icon);
        q.v.Children().InsertAtTop(q.icon);
        if (g_cfg.style.names) Text(q.v, f.name, 11.5f, FW_NORMAL, Ink(236), kCellW / 2, 57, 1, kCellW - 5);
        c.grid.Children().InsertAtTop(q.v);
        c.cells.push_back(q);
    }
    c.scroll = 0;
    Flow(c, false);
}
// 按顺序排好；正拖着图标经过时，在落点那里留一个空位
void Desk::Flow(Card& c, bool animate) {
    if (!c.grid) return;
    auto [per, cw, rh] = ShelfOf(c);
    int n = 0;
    for (auto& q : c.cells) {
        bool me = lift_.on && q.path == lift_.path;
        q.v.Opacity(me ? 0.f : 1.f);
        if (me) continue;
        if (lift_.on && lift_.over == c.uid && n == lift_.slot) n++;
        float x = P(kPadL + n % per * cw + (cw - kCellW) / 2), y = P(n / per * rh);
        auto offset = q.icon.Offset();
        auto size = q.icon.Size();
        float pad = g_cfg.style.names ? P(3) : offset.x;
        q.bounds = { (LONG)(x + pad), (LONG)(y + offset.y), (LONG)(x + P(kCellW) - pad),
            (LONG)(y + (g_cfg.style.names ? std::min(P(65), P(rh)) : offset.y + size.y)) };
        if (animate) { g_gfx.Spring(q.v, L"Offset.X", x, .82f, 46); g_gfx.Spring(q.v, L"Offset.Y", y, .82f, 46); }
        else q.v.Offset({ x, y, 0 });
        n++;
    }
    if (lift_.on && lift_.over == c.uid && lift_.slot >= n) n++;
    float view = c.h / k_ - kGridY - 5;
    c.maxScroll = std::max(0.f, (n + per - 1) / per * rh - view);
    if (c.maxScroll < 2) c.maxScroll = 0;
    c.thumb.Opacity(c.maxScroll > 0 ? 1.f : 0.f);
    if (c.scroll > c.maxScroll) Scroll(c, c.maxScroll);
}
void Desk::Scroll(Card& c, float to) {
    if (!c.grid) return;
    c.scroll = std::clamp(to, 0.f, c.maxScroll);
    g_gfx.Spring(c.grid, L"Offset.Y", -P(c.scroll), 1, 44);
    if (c.maxScroll > 0) g_gfx.Spring(c.thumb, L"Offset.Y", P(kGridY + 4 + c.scroll / c.maxScroll * (c.h / k_ - kGridY - 5 - 42)), 1, 44);
}
RECT Desk::BoxViewport(const Card& c) const {
    return { (LONG)c.x, (LONG)(c.y + (c.grid ? P(kGridY) : 0)), (LONG)(c.x + c.w),
        (LONG)(c.y + c.h - (c.grid ? P(kGridY + 5) - P(kGridY) : 0)) };
}
RECT Desk::VisibleCell(const Card& c, const Cell& cell) const {
    RECT view = BoxViewport(c), bounds = cell.bounds, visible{};
    OffsetRect(&bounds, view.left, view.top - (c.grid ? (LONG)P(c.scroll) : 0));
    IntersectRect(&visible, &bounds, &view);
    return visible;
}
int Desk::CellAt(Card& c, POINT p) {
    if (c.kind != Boxes || !c.grid || edit_) return -1;
    float x = (p.x - c.x) / k_ - kPadL, y = (p.y - c.y) / k_ - kGridY;
    auto [per, cw, rh] = ShelfOf(c);
    if (x < 0 || x >= per * cw || y < 0 || y > c.h / k_ - kGridY - 5) return -1;
    int i = (int)((y + c.scroll) / rh) * per + std::min(per - 1, (int)(x / cw));
    return i < (int)c.cells.size() ? i : -1;
}
void Desk::Open(Card& from) {                          // 小盒子展开成一大块，其他卡片暗下去
    ClosePopup();
    auto* b = g_cfg.FindBox(from.box);
    if (!b) return;
    float cx = from.x + from.w / 2, cy = from.y + from.h / 2;
    int id = from.box, rows = std::clamp(((int)Shown(id).size() + 4) / 5, 2, 6);
    auto& c = NewCard(POP + BOX + id, 4, 4);
    c.popup = true;
    c.w = P(kWide); c.h = P(kGridY + 10 + rows * 74.f);
    c.x = std::round(std::clamp(cx - c.w / 2, P(20), W_ - c.w - P(20)));
    c.y = std::round(std::clamp(cy - c.h / 2, P(20), std::max(P(20), dockTop_ - c.h - P(6))));
    MakeVisual(c);
    c.root.Offset({ c.x, c.y, 0 });
    c.root.CenterPoint({ cx - c.x, cy - c.y, 0 });
    if (look_.animate) { c.root.Scale({ .4f, .4f, 1 }); c.root.Opacity(0); }
    for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c.root, n, 1, .8f, 46);
    g_gfx.Fade(c.root, 1, 120);
    g_gfx.Fade(layer_, .28f, 220);
    Region();
}
void Desk::ClosePopup() {
    for (auto i = cards_.begin(); i != cards_.end(); ++i) if (i->popup) {
        if (dying_) top_.Children().Remove(dying_);
        dying_ = i->root;
        for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(dying_, n, .4f, 1, 40);
        g_gfx.Fade(dying_, 0, 140);
        SetTimer(input_, T_DROP, 220, nullptr);
        g_gfx.Fade(layer_, 1, 200);
        std::erase_if(zones_, [&](Zone& z) { return z.uid == i->uid; });
        hot_ = hotCell_ = hotCard_ = -1;
        cards_.erase(i);
        Region();
        return;
    }
}

// ---- 拎起图标，放到别的盒子里 ----
void Desk::LiftIcon(Card& c, int cell, POINT p) {
    if (!boxSelection_.contains(c.cells[cell].path)) {
        ClearBoxSelection(); selected_.clear(); anchor_.clear(); MarkSelection();
    }
    lastBoxPath_.clear();
    auto& cp = g_gfx.comp;
    lift_.path = c.cells[cell].path; lift_.from = c.box; lift_.over = c.uid; lift_.slot = cell; lift_.on = true; lift_.gx = -1;
    lift_.v = cp.CreateContainerVisual();
    float ic = P(50);
    lift_.v.Size({ ic, ic }); lift_.v.CenterPoint({ ic / 2, ic / 2, 0 });
    auto s = cp.CreateSpriteVisual();
    s.Size({ ic, ic });
    if (auto& f = files_[lift_.path]; f.icon) s.Brush(f.icon);
    auto sh = cp.CreateDropShadow();
    sh.BlurRadius(P(16)); sh.Offset({ 0, P(6), 0 }); sh.Opacity(.45f); sh.Color({ 255, 0, 0, 0 });
    if (s.Brush()) sh.Mask(s.Brush());
    s.Shadow(sh);
    lift_.v.Children().InsertAtTop(s);
    auto count = boxSelection_.size() + selected_.size();
    if (count > 1) {
        auto label = MakeText(std::to_wstring(count), P(13), FW_SEMIBOLD, 0xFFFFFFFF, (int)P(60));
        int h = std::max((int)P(21), label.h + 2), w = std::max(h, label.w + (int)P(10));
        Put(lift_.v, MakeRound(w, h, h / 2.f, 0xFF1766D3), ic - w / 2.f, -h / 2.f);
        Put(lift_.v, label, ic - label.w / 2.f, -label.h / 2.f);
    }
    all_.Children().InsertAtTop(lift_.v);
    lift_.v.Scale({ .84f, .84f, 1 });
    for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(lift_.v, n, 1.18f, .55f, 50);
    LiftTo(p);
}
void Desk::LiftTo(POINT p) {
    float ic = P(50);
    lift_.p = p;
    lift_.v.Offset({ p.x - ic / 2, p.y - ic / 2, 0 });
    g_gfx.Spring(lift_.v, L"RotationAngleInDegrees", std::clamp((p.x - lastX_) * .5f / k_, -16.f, 16.f), .45f, 80);
    lastX_ = (float)p.x;
    SetTimer(input_, T_CALM, 70, nullptr);
    Card* c = Hit(p);
    if (!c) for (auto& x : cards_) if (x.popup) { ClosePopup(); break; }       // 拖出展开的盒子，它就合上
    int over = c && c->kind == Boxes ? c->uid : -1, was = lift_.over, slot = 0;
    if (over >= 0 && c->grid) {
        float x = (p.x - c->x) / k_ - kPadL, y = (p.y - c->y) / k_ - kGridY + c->scroll;
        int n = (int)std::count_if(c->cells.begin(), c->cells.end(), [&](Cell& q) { return q.path != lift_.path; });
        auto [per, cw, rh] = ShelfOf(*c);
        slot = std::clamp((int)std::floor(std::max(0.f, y) / rh) * per + std::clamp((int)(x / cw), 0, per - 1), 0, n);
    }
    int edge = 0;                                                            // 在上下边缘停一会儿，盒子自己滚
    if (over >= 0 && c->maxScroll > 0) { float e = (p.y - c->y) / k_; edge = e > c->h / k_ - 20 ? 1 : e < kGridY + 4 ? -1 : 0; }
    if (edge != edge_) { edge_ = edge; if (edge) SetTimer(input_, T_EDGE, 420, nullptr); else KillTimer(input_, T_EDGE); }
    if (over != was || slot != lift_.slot) {
        lift_.over = over; lift_.slot = slot;
        for (int u : { was, over }) if (auto* b = At(u)) {
            Flow(*b, true);
            if (was != over) for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(b->root, n, u == over && !b->popup ? (b->size == S ? 1.07f : 1.02f) : 1.f, .6f, 50);
        }
    }
    // 空白处：松手就在这里新建一个盒子
    float step = Half();
    logic::Slot s{ -1, std::clamp((int)std::round((p.x - x0_) / step - 1), 0, cols_ - 2), std::clamp((int)std::round((p.y - y0_) / step - 1), 0, rows_ - 2), 2, 2 };
    bool empty = !c && !edit_ && logic::Fits(Slots(), s, cols_, rows_);
    lift_.gx = empty ? s.x : -1; lift_.gy = s.y;
    Ghost(empty, std::round(x0_ + s.x * step), std::round(y0_ + s.y * step), Side(2), Side(2));
}
void Desk::MoveItems(const vector<wstring>& paths, int to, int at) {
    auto* t = g_cfg.FindBox(to);
    if (!t || paths.empty()) return;
    // 与逐个拖入一样，重复出现的条目按最后一次的位置排。每个受影响的盒子只重画一次。
    std::set<wstring, PathLess> moving;
    vector<wstring> order;
    for (auto p = paths.rbegin(); p != paths.rend(); ++p)
        if (!p->empty() && moving.insert(*p).second) order.push_back(*p);
    if (order.empty()) return;
    auto before = g_cfg.boxes;
    auto prev = g_cfg.loose;
    bool fromDesktop = std::erase_if(g_cfg.loose, [&](const auto& f) { return moving.contains(f.path); }) != 0;
    std::set<int> changed{ to };
    for (auto& b : g_cfg.boxes)
        if (std::erase_if(b.items, [&](const wstring& p) { return moving.contains(p); })) changed.insert(b.id);
    auto pos = t->items.begin();                       // at 数的是看得见的图标，藏起来的不算
    for (int n = std::max(0, at); pos != t->items.end() && (files_[*pos].gone || n-- > 0); ++pos) {}
    t->items.insert(pos, order.rbegin(), order.rend());
    if (!g_cfg.SaveBoxes(false, fromDesktop)) { g_cfg.boxes = std::move(before); g_cfg.loose = std::move(prev); }
    if (fromDesktop) DrawSurface();
    for (int id : changed) FillBoxes(id);
    Changed();
}
void Desk::LiftEnd(POINT p, bool drop) {
    auto l = lift_;
    lift_.on = false; lift_.v = nullptr;
    KillTimer(input_, T_CALM); KillTimer(input_, T_EDGE); edge_ = 0;
    Ghost(false);
    for (auto& c : cards_) if (c.kind == Boxes) for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c.root, n, 1, .6f, 50);
    Card* to = drop ? At(l.over) : nullptr;
    auto paths = boxSelection_.contains(l.path) ? Selected() : vector<wstring>{ l.path };
    if (to) {
        // 拖动预览只提起鼠标下的图标，插入时还要扣掉落点之前的同组选项。
        int slot = l.slot, seen = 0;
        if (to->grid && paths.size() > 1) for (auto& q : to->cells) {
            if (q.path == l.path) continue;
            if (seen++ >= l.slot) break;
            if (boxSelection_.contains(q.path)) --slot;
        }
        ClearBoxSelection();
        MoveItems(paths, to->box, to->grid ? slot : INT_MAX);
    }
    else if (drop && l.gx >= 0) {
        int id = NewBox(L"新盒子", l.gx, l.gy);
        ClearBoxSelection(); MoveItems(paths, id, 0);
        to = At(BOX + id);
        if (to) AskName(id, { (LONG)to->x, (LONG)(to->y + to->h) });
    } else { FillBoxes(l.from); to = nullptr; }
    // 图标从手里滑进新位置
    if (to && to->grid) for (auto& q : to->cells) if (q.path == l.path) {
        auto e = q.v.Offset();
        q.v.Offset({ p.x - to->x - P(kCellW / 2), p.y - to->y - P(kGridY) + P(to->scroll) - P(24), 0 });
        g_gfx.Spring(q.v, L"Offset.X", e.x, .78f, 50); g_gfx.Spring(q.v, L"Offset.Y", e.y, .78f, 50);
    }
    all_.Children().Remove(l.v);
}
void Desk::Drop(HDROP d) {                              // 从文件夹窗口里拖文件进来：只是放个入口，不搬动文件
    POINT p; DragQueryPoint(d, &p);
    Card* c = Hit(p);
    int to = c && c->kind == Boxes ? c->box : g_cfg.inbox;
    // 从资源管理器重复拖入时只添加新入口。主动在盒子之间拖动或用菜单才能换组。
    std::set<wstring, PathLess> known;
    for (auto& b : g_cfg.boxes) known.insert(b.items.begin(), b.items.end());
    vector<wstring> paths;
    for (UINT i = 0, n = DragQueryFileW(d, ~0u, nullptr, 0); i < n; i++) {
        UINT len = DragQueryFileW(d, i, nullptr, 0);
        if (!len) continue;
        wstring f((size_t)len + 1, L'\0');
        if (DragQueryFileW(d, i, f.data(), len + 1) != len) continue;
        f.resize(len);
        if (!known.insert(f).second) continue;
        wstring ext; DWORD a = GetFileAttributesW(f.c_str());
        files_[f].name = Tidy(f.substr(f.rfind(L'\\') + 1), a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY), &ext);
        paths.push_back(std::move(f));
    }
    DragFinish(d);
    if (!c && menuOwner_ && !g_cfg.oldIcons) {
        std::erase_if(paths, [](const auto& path) { return desktop::DesktopPath(path); });
        if (paths.empty()) return;
        requested_ = p; targetBox_ = -1; pasteUntil_ = GetTickCount64() + 5000; selected_.clear();
        if (!desktop::CopyHere(menuOwner_, paths)) pasteUntil_ = 0;
        RefreshItems();
        return;
    }
    MoveItems(paths, to);
    RefreshItems();                                    // 拖进来的可能是之前藏起来的那个
}

// ---- 音浪 ----
void Desk::WaveInk() {
    auto g = g_gfx.comp.CreateLinearGradientBrush();
    g.StartPoint({ 0, 0 }); g.EndPoint({ 0, 1 });
    BYTE v = waveDay_ ? 30 : 255;
    g.ColorStops().Append(g_gfx.comp.CreateColorGradientStop(0, { 245, v, v, v }));
    g.ColorStops().Append(g_gfx.comp.CreateColorGradientStop(1, { 150, v, v, v }));
    for (auto& b : bars_) b.Brush(g);
}
void Desk::Wave() {
    float v[Spectrum::N];
    g_spec.Read(v);
    for (int i = 0; i < Spectrum::N; i++) if (std::abs(v[i] - barNow_[i]) > .004f) { barNow_[i] = v[i]; bars_[i].Scale({ 1, .02f + .98f * v[i], 1 }); }
}

void Desk::Watch(bool on) { watched_ = on; if (on) SetVisible(true); }
void Desk::SetVisible(bool on) {
    if (visible_ != on) {
        visible_ = on;
        if (on) { beat_ = 4; SetTimer(input_, T_PERF, look_.battery ? 5000 : 2000, nullptr); Fill(Clock); Seconds(); }
        else { KillTimer(input_, T_PERF); if (edit_) SetEdit(false); }
    }
    bool sec = visible_ && (focus_.Running() || (media_.has && media_.playing && media_.len > 1));
    if (sec != secondsRunning_) {
        if (sec) secondsRunning_ = SetTimer(input_, T_SEC, 1000, nullptr) != 0;
        else { KillTimer(input_, T_SEC); secondsRunning_ = false; }
    }
    bool wave = visible_ && !look_.battery && look_.animate && media_.has && media_.playing && g_cfg.style.wave;
    if (wave != waving_) {
        waving_ = wave;
        if (wave) g_spec.Start(input_, WM_WAVE); else g_spec.Stop();
        g_gfx.Fade(wave_, wave ? 1.f : 0.f, 500);
    }
}

void Desk::SetNative(bool native) {
    if (g_cfg.oldIcons == native || desktop::Busy() || press_ >= 0 || lift_.on) return;
    if (selecting_) EndSelection(false, {});
    ClosePopup();
    if (edit_) SetEdit(false);
    g_cfg.oldIcons = native;
    if (!g_cfg.SaveDesk()) { g_cfg.oldIcons = !native; return; }
    ClearBoxSelection();
    if (boxOwner_) { DestroyWindow(boxOwner_); boxOwner_ = nullptr; }
    selected_.clear(); anchor_.clear(); hoverFile_.clear(); rename_.clear(); doublePath_.clear();
    pasteUntil_ = 0; targetBox_ = -1;
    SyncDesktop();
    RefreshItems();
}
void Desk::SyncDesktop() {
    // 复用现有的不激活输入层。真正接收焦点的菜单宿主没有屏幕面积。
    if (g_cfg.desk && !g_cfg.oldIcons) {
        if (!menuOwner_) {
            menuOwner_ = desktop::CreateMenuOwner(input_);
            if (menuOwner_) { Region(); DrawSurface(); }
        }
        if (menuOwner_) { deskicons::Hide(); return; }
    } else if (menuOwner_ && !desktop::Busy()) {
        DestroyWindow(menuOwner_);
        menuOwner_ = nullptr;
        Region();
        DrawSurface();
    }
    deskicons::Show();
}
void Desk::Evaluate(const vector<HWND>& wins) {
    Behind();
    LONG area = 0, all = (LONG)W_ * H_;                 // 有窗口几乎盖满这块屏，小组件就休息
    for (HWND h : wins) {
        if (IsIconic(h)) continue;
        RECT r = FrameRect(h), x;
        if (IntersectRect(&x, &r, &mon_.rc)) area = std::max(area, (x.right - x.left) * (x.bottom - x.top));
    }
    SetVisible(area < all * .93f || watched_);
    // “显示桌面”会把桌面整个提到前面来，这时把小组件重新放到它上面
    HWND fg = GetForegroundWindow();
    wchar_t c[32]{};
    GetClassNameW(fg, c, 32);
    const UINT keep = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    const bool shell = !wcscmp(c, L"WorkerW") || !wcscmp(c, L"Progman");
    if (shell) {
        bool under = false;
        for (HWND h = GetWindow(input_, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV)) if (h == fg) under = true;
        if (under) for (HWND h : { visual_, input_ }) { SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, keep); SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, keep); }
    } else for (HWND h : { visual_, input_ }) SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, keep);
    if (!g_cfg.oldIcons) SyncDesktop();
}
void Desk::AudioDeviceChanged() {
    if (waving_) { g_spec.Stop(); g_spec.Start(input_, WM_WAVE); }
}
void Desk::MediaChanged() {
    MediaInfo m = g_sound.Media();
    double due = media_.pos + (media_.playing ? (GetTickCount64() - media_.at) / 1000. : 0.);
    bool same = m.has == media_.has && m.playing == media_.playing && m.title == media_.title && m.artist == media_.artist && m.art.w == media_.art.w && m.art.px == media_.art.px
        && std::abs(due - m.pos) < 1.5 && std::abs(m.len - media_.len) < 1;
    media_ = std::move(m);
    if (!same) Fill(Music);
    SetVisible(visible_);
}
void Desk::Tick() {
    if (visible_) Fill(Clock);
    static int day = -1;
    SYSTEMTIME t; GetLocalTime(&t);
    if (day >= 0 && day != t.wDay) { calShift_ = 0; Fill(Calendar); Fill(Count); }
    day = t.wDay;
}

// ---- 操作 ----
Desk::Card* Desk::Hit(POINT p) {
    for (auto i = cards_.rbegin(); i != cards_.rend(); ++i) {
        if (p.x >= i->x && p.y >= i->y && p.x < i->x + i->w && p.y < i->y + i->h) return &*i;
        if (i->popup) return nullptr;                  // 展开着的时候，下面的卡片先不理
    }
    return nullptr;
}
int Desk::ZoneAt(Card* c, POINT p) {
    if (!c) return -1;
    POINT q{ p.x - (LONG)c->x, p.y - (LONG)c->y };
    for (int i = (int)zones_.size() - 1; i >= 0; i--) if (zones_[i].uid == c->uid && (zones_[i].id < 0) == edit_ && PtInRect(&zones_[i].rc, q)) return i;
    return -1;
}

void Desk::Do(const Zone& z, POINT p) {
    auto* c = At(z.uid);
    if (!c) return;
    if (z.id == Z_CLOSE) {
        if (c->kind == Boxes) { POINT q; GetCursorPos(&q); Menu(*c, -1, p); } else Remove(z.uid);
        return;
    }
    if (z.id == Z_SIZE) { auto v = Sizes(c->kind); auto i = std::find(v.begin(), v.end(), c->size); Resize(z.uid, i == v.end() || i + 1 == v.end() ? v[0] : *(i + 1)); return; }
    switch (c->kind) {
    case Calendar: calShift_ = z.id == 3 ? 0 : calShift_ + (z.id == 1 ? -1 : 1); Fill(Calendar); break;
    case Music:
        if (z.id == 4) g_sound.Seek(std::clamp((p.x - c->x - seek_.left) / (double)(seek_.right - seek_.left), 0., 1.) * media_.len);
        else g_sound.Command(z.id == 1 ? -1 : z.id == 2 ? 0 : 1);
        break;
    case Boxes:
        if (z.id == Z_OPEN) Open(*c);
        if (z.id == Z_TITLE) {                          // 标题点两下改名字
            ULONGLONG t = GetTickCount64();
            if (clickBox_ == c->box && t - clickAt_ < GetDoubleClickTime()) AskName(c->box, { (LONG)c->x, (LONG)c->y });
            clickAt_ = t; clickBox_ = c->box;
        }
        break;
    case Todo:
        if (z.id == 1) { AskTodo(); break; }
        if (int i = z.id - 100; i >= 0 && i < (int)g_cfg.todo.size()) {
            auto t = g_cfg.todo[i];
            t.first = !t.first;
            g_cfg.todo.erase(g_cfg.todo.begin() + i);           // 做完的沉到下面，没做的留在上面
            auto at = std::find_if(g_cfg.todo.begin(), g_cfg.todo.end(), [](auto& x) { return x.first; });
            g_cfg.todo.insert(at, t);
            g_cfg.SaveDesk();
            Fill(Todo);
        }
        break;
    case Focus:
        if (z.id == 2) focus_.Reset(g_cfg.focusMin);
        else if (focus_.Running()) focus_.Pause(GetTickCount64());
        else focus_.Start(GetTickCount64());
        UpdateFocus();
        break;
    case Count: g_cfg.countTo = (g_cfg.countTo + 1) % 4; g_cfg.SaveDesk(); Fill(Count); break;
    default: break;
    }
}
void Desk::RestoreFocus(const logic::FocusSession& session) {
    if (!session.remaining || session.Idle(g_cfg.focusMin) || !At(Focus)) return;
    focus_ = session;
    UpdateFocus();
}
void Desk::UpdateFocus() {
    KillTimer(input_, T_FOCUS);
    auto now = GetTickCount64();
    unsigned ms = focus_.Left(now);
    if (!ms) { FocusDone(); return; }
    if (focus_.Running() && !SetTimer(input_, T_FOCUS, ms, nullptr)) {
        focus_.Pause(now);
        if (onNotify) onNotify(L"\xE946", L"计时器未启动，请再试一次", 0xFFFFD166);
    }
    Fill(Focus);
    SetVisible(visible_);
}
void Desk::FocusDone() {
    focus_.Reset(g_cfg.focusMin);
    Fill(Focus);
    SetVisible(visible_);
    MessageBeep(MB_ICONASTERISK);
    if (onNotify) onNotify(L"\xE73E", std::to_wstring(g_cfg.focusMin) + L" 分钟专注完成，休息一下", 0xFFFFB35C);
}
void Desk::AskTodo() {
    auto* c = At(Todo);
    if (!c) return;
    RECT r{ mon_.rc.left + (LONG)(c->x + P(16)), mon_.rc.top + (LONG)(c->y + P(50)), 0, 0 };
    r.right = r.left + (LONG)(c->w - P(32)); r.bottom = r.top + (LONG)P(38);
    AskText(input_, r, P(16), L"", L"写点要做的事，按回车", [](const wstring& t) {
        auto at = std::find_if(g_cfg.todo.begin(), g_cfg.todo.end(), [](auto& x) { return x.first; });
        g_cfg.todo.insert(at, { false, t });
        g_cfg.SaveDesk();
        if (HWND h = FindWindowW(L"QiDeskInput", nullptr)) if (auto* d = (Desk*)GetWindowLongPtrW(h, GWLP_USERDATA)) { d->todoTop_ = 9999; d->Fill(Todo); }
    });
}
void Desk::AskName(int id, POINT at) {
    auto* b = g_cfg.FindBox(id);
    if (!b) return;
    RECT r{ mon_.rc.left + at.x + (LONG)P(8), mon_.rc.top + at.y + (LONG)P(6), 0, 0 };
    if (remote_) { POINT q; GetCursorPos(&q); r.left = q.x - (LONG)P(80); r.top = q.y + (LONG)P(12); }
    r.right = r.left + (LONG)P(230); r.bottom = r.top + (LONG)P(38);
    AskText(input_, r, P(16), b->name, L"给盒子起个名字", [id](const wstring& t) {
        if (auto* b = g_cfg.FindBox(id)) { b->name = t.substr(0, 16); while (iswspace(b->name.back())) b->name.pop_back(); }     // 配置文件会吃掉行尾空格
        g_cfg.SaveBoxes();
        if (HWND h = FindWindowW(L"QiDeskInput", nullptr)) if (auto* d = (Desk*)GetWindowLongPtrW(h, GWLP_USERDATA)) { d->FillBoxes(id); d->Changed(); }
    });
}
void Desk::RenameBox(int id) { bool r = remote_; remote_ = true; AskName(id, {}); remote_ = r; }

// 盒内文件交给统一的 Windows 文件菜单，卡片本身的设置只在标题和空白处显示。

void Desk::Menu(Card& c, int cell, POINT p) {
    // 小号盒子的九宫格预览没有滚动网格。右键只命中点到的那枚图标，左键仍展开。
    if (c.kind == Boxes && !edit_ && !c.popup && c.size == S && cell < 0) {
        for (int i = 0; i < (int)c.cells.size(); ++i) {
            auto rc = VisibleCell(c, c.cells[i]);
            if (PtInRect(&rc, p)) { cell = i; break; }
        }
    }
    if (cell >= 0 && cell < (int)c.cells.size()) {
        BoxFileMenu(c.box, c.cells[cell].path, p);
        return;
    }
    enum { DEL = 1, HIDE, KILL, NAME, INBOX, NEWBOX, EDIT, STUDIO, WORK, DESKTOP, SINGLE_OPEN, PASTE_BOX, SIZE = 20, ADD = 40, MIN = 60 };
    static_assert(MIN + 60 < desktop::NewMenu::first);
    static const wchar_t* sizes[] = { L"小", L"中", L"大", L"长" };
    Kind k = c.kind;
    int todo = -1, uid = c.uid % POP, box = c.box;
    POINT q{ p.x - (LONG)c.x, p.y - (LONG)c.y };
    if (k == Todo) for (auto& z : zones_) if (z.uid == Todo && z.id >= 100 && PtInRect(&z.rc, q)) todo = z.id - 100;
    const POINT org{ (LONG)c.x, (LONG)c.y };            // 菜单开着时卡片可能重建，先把要用的都记下来
    HMENU m = CreatePopupMenu();
    auto add = [&](HMENU to, UINT id, const wchar_t* t, bool on = false) { AppendMenuW(to, MF_STRING | (on ? MF_CHECKED : 0), id, t); };
    auto line = [&] { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
    wstring task;
    if (todo >= 0 && todo < (int)g_cfg.todo.size()) {
        task = g_cfg.todo[todo].second;
        if (!g_cfg.todo[todo].first) {
            auto* timer = At(Focus);
            if (!timer || timer->gx < 0) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"请先在桌面放一张专注卡片");
            else if (!focus_.Idle(g_cfg.focusMin)) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"请先完成或重置本轮专注");
            else add(m, WORK, (L"专注这件事（" + std::to_wstring(g_cfg.focusMin) + L" 分钟）").c_str());
        }
        add(m, DEL, L"删掉这件事"); line();
    }
    if (k == Focus) { for (int v : { 15, 25, 45, 60 }) add(m, MIN + v, (std::to_wstring(v) + L" 分钟").c_str(), g_cfg.focusMin == v); line(); }
    HWND owner = k == Boxes ? FileOwner() : menuOwner_;
    if (!owner) owner = input_;
    desktop::NewMenu native;
    if (k == Boxes) {
        if (!native.Attach(owner, m, desktop::Directory(), false))
            add(m, DESKTOP, L"打开桌面文件夹…");
        add(m, PASTE_BOX, L"粘贴到这个盒子\tCtrl+V");
        add(m, NAME, L"重命名收纳盒");
        add(m, SINGLE_OPEN, L"单击打开盒内图标", g_cfg.view.singleOpen);
        add(m, INBOX, L"自动收纳外部新文件", g_cfg.view.collect && g_cfg.inbox == box);
    }
    if (auto v = Sizes(k); v.size() > 1) {
        HMENU sub = CreatePopupMenu();
        for (int s : v) add(sub, SIZE + s, sizes[s], SizeOf(uid) == s);
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING | MF_GRAYED, 0, L"直接拉卡片的边，想多大都行");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, L"大小");
    }
    if (k != Boxes) add(m, HIDE, L"从桌面拿掉");
    else if (g_cfg.boxes.size() > 1) {
        HMENU confirm = CreatePopupMenu();
        add(confirm, KILL, L"确认删除盒子并转移里面的入口");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)confirm, L"删掉这个盒子");
    }
    else AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"至少保留一个收纳盒");
    line();
    HMENU more = CreatePopupMenu();
    add(more, NEWBOX, L"新的收纳盒");
    for (int i = 0; i < Kinds; i++) if (i != Boxes && !At(i)) add(more, ADD + i, Name(i));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)more, L"添加");
    add(m, EDIT, L"调整桌面", edit_);
    add(m, STUDIO, L"打开桌面工作台…");
    POINT at{ p.x + mon_.rc.left, p.y + mon_.rc.top };
    if (remote_) GetCursorPos(&at);
    HWND previous = GetForegroundWindow();
    if (owner != input_) desktop::Activate(owner);
    else SetForegroundWindow(input_);
    int r = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    // Windows 的 NewMenu 在执行命令时仍会查询子菜单，调用完成后才能销毁它。
    const bool invoked = native.Invoke(r, at);
    DestroyMenu(m);
    if (GetForegroundWindow() == input_ && previous && previous != input_ && IsWindow(previous))
        SetForegroundWindow(previous);
    if (r == DESKTOP) { desktop::OpenFolder(input_); return; }
    if (r == PASTE_BOX) { PostMessageW(input_, desktop::pasteBox, box, MAKELPARAM(p.x,p.y)); return; }
    if (r == SINGLE_OPEN) {
        g_cfg.view.singleOpen = !g_cfg.view.singleOpen;
        if (!g_cfg.SaveSurface()) g_cfg.view.singleOpen = !g_cfg.view.singleOpen;
        return;
    }
    if (r >= (int)desktop::NewMenu::first && r <= (int)desktop::NewMenu::last) {
        if (invoked) {
            requested_ = p; targetBox_ = box;
            PostMessageW(input_, desktop::refresh, 0, 0);
        }
        return;
    }
    if (r == WORK && todo >= 0 && todo < (int)g_cfg.todo.size() && !g_cfg.todo[todo].first
        && g_cfg.todo[todo].second == task && At(Focus) && focus_.StartTask(task, g_cfg.focusMin, GetTickCount64())) UpdateFocus();
    if (r == DEL && todo >= 0 && todo < (int)g_cfg.todo.size() && g_cfg.todo[todo].second == task) { g_cfg.todo.erase(g_cfg.todo.begin() + todo); g_cfg.SaveDesk(); Fill(Todo); }
    if (r >= MIN) { g_cfg.focusMin = r - MIN; focus_.Reset(g_cfg.focusMin); g_cfg.SaveDesk(); UpdateFocus(); }
    else if (r >= ADD) Add(r - ADD);
    else if (r >= SIZE) { ClosePopup(); Resize(uid, r - SIZE); }
    if (r == NAME) AskName(box, org);
    if (r == INBOX) {
        int prev = g_cfg.inbox; bool was = g_cfg.view.collect;
        g_cfg.view.collect = !was || prev != box; g_cfg.inbox = box;
        if (!g_cfg.SaveBoxes(false, true)) { g_cfg.inbox = prev; g_cfg.view.collect = was; }
        Changed();
    }
    if (r == NEWBOX) { int id = NewBox(L"新盒子"); if (auto* b = At(BOX + id)) AskName(id, { (LONG)b->x, (LONG)(b->y + b->h) }); }
    if (r == KILL) DeleteBox(box);
    if (r == HIDE) Remove(uid);
    if (r == EDIT) SetEdit(!edit_);
    if (r == STUDIO && onStudio) onStudio();
}

LRESULT CALLBACK Desk::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* v = (Desk*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (v && v->input_) return v->On(m, w, l);
    return DefWindowProcW(h, m, w, l);
}
void Desk::Mouse(UINT m, POINT p, WPARAM w) {
    remote_ = true;
    On(m, w, MAKELPARAM(p.x, p.y));
    remote_ = false;
}

void Desk::DragTo(POINT p) {
    auto* c = At(press_);
    if (!c) return;
    float x = p.x - dx_, y = p.y - dy_, step = Half();
    c->root.Offset({ x, y, 0 });
    g_gfx.Spring(c->root, L"RotationAngleInDegrees", std::clamp((p.x - lastX_) * .22f / k_, -5.f, 5.f), .45f, 80);   // 甩起来会晃，停住就慢慢摆正
    SetTimer(input_, T_CALM, 70, nullptr);
    lastX_ = (float)p.x;
    logic::Slot s{ c->uid, (int)std::round((x - x0_) / step), (int)std::round((y - y0_) / step), c->gw, c->gh };
    s.x = std::clamp(s.x, 0, cols_ - s.w); s.y = std::clamp(s.y, 0, rows_ - s.h);
    if (s.x == c->gx && s.y == c->gy) return;
    auto v = logic::Arrange(base_, s, cols_, rows_);      // 每次都从起手时的样子算，别的卡片不会越挤越乱
    if (logic::Lost(base_, v)) return;                    // 会把别人挤没，就不放这里
    Apply(v);
    Layout(true, c->uid);
    Ghost(true, c->x, c->y, c->w, c->h);
}

LRESULT Desk::On(UINT m, WPARAM w, LPARAM l) {
    HWND h = input_;
    POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    auto grow = [&](int uid, int i, float s, float damp, int ms) {
        auto* c = At(uid);
        if (!c || i < 0 || i >= (int)c->cells.size()) return;
        g_gfx.Spring(c->cells[i].v, L"Scale.X", s, damp, ms); g_gfx.Spring(c->cells[i].v, L"Scale.Y", s, damp, ms);
    };
    auto hover = [&](int z, int uid, int cell) {
        if (z != hot_) {
            if (hot_ >= 0 && hot_ < (int)zones_.size() && zones_[hot_].hot) g_gfx.Fade(zones_[hot_].hot, 0, 180);
            if (z >= 0 && zones_[z].hot) g_gfx.Fade(zones_[z].hot, 1, 90);
            hot_ = z;
        }
        if (cell != hotCell_ || uid != hotCard_) { grow(hotCard_, hotCell_, 1, .62f, 44); grow(uid, cell, 1.12f, .62f, 44); hotCell_ = cell; hotCard_ = uid; }
    };
    auto off = [&] { hover(-1, -1, -1); };
    if (!remote_ && !lift_.on && press_ < 0 && !pull_.side &&
        (selecting_ || (menuOwner_ && !g_cfg.oldIcons) || m == WM_LBUTTONDOWN) &&
        SurfaceInput(m, w, p)) { if (selecting_) { off(); Grip(-1, 0); } return 0; }
    if (!remote_ && !selecting_ && (m == WM_LBUTTONDOWN || m == WM_RBUTTONUP)) {
        auto* c = Hit(p);
        // 右键已选文件或从已选文件拖动时保留整组。
        if (!c || c->kind != Boxes || (CellAt(*c, p) < 0 && !(m == WM_RBUTTONUP && c->size == S))) {
            ClearBoxSelection();
            selected_.clear(); anchor_.clear(); MarkSelection();
        }
    }
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        if (g_test && !remote_ && !(w & 0x8000) && (press_ >= 0 || lift_.on)) return 0;       // 自动测试时不受真鼠标影响
        light_.InsertScalar(L"X", (float)p.x); light_.InsertScalar(L"Y", (float)p.y);
        if (!tracking_) {
            POINT real; GetCursorPos(&real);
            TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, h, 0 };
            if (!remote_ && (!g_test || WindowFromPoint(real) == h)) TrackMouseEvent(&t);
            tracking_ = true;
            g_gfx.Spring(light_, L"On", 1, 1, 70);
        }
        if (lift_.on) { LiftTo(p); return 0; }
        if (pull_.side) { SizeTo(p); return 0; }
        if (press_ >= 0 && !drag_ && !held_ && std::hypot((float)p.x - p0_.x, (float)p.y - p0_.y) > 8 * k_) {
            KillTimer(h, T_HOLD);
            auto* c = At(press_);
            lastX_ = (float)p.x;
            if (c && pressCell_ >= 0) {
                if (g_cfg.style.lock && !edit_) return 0;
                if (pressCell_ >= (int)c->cells.size() || c->cells[pressCell_].path != pressPath_) return 0;
                off(); Grip(-1, 0); int i = pressCell_; pressCell_ = -1; LiftIcon(*c, i, p); return 0;
            }
            if (c && pressZoneId_ == Z_SIZE) {       // 调整模式右下角的圆钮：点一下换大小，拖着走就是拉大小
                pressZoneId_ = 0;
                pull_ = { 2 | 8, p0_, c->x, c->y, c->w, c->h, { c->uid, c->gx, c->gy, c->gw, c->gh } };
                pull_.now = pull_.s; base_ = Slots();
                SizeTo(p);
                return 0;
            }
            bool title = c && c->kind == Boxes && pressZoneId_ == Z_TITLE;
            if (c && !c->popup && (!pressZoneId_ || title) && (edit_ || !g_cfg.style.lock)) {
                drag_ = true;
                off(); Grip(-1, 0);
                dx_ = p0_.x - c->x; dy_ = p0_.y - c->y;
                base_ = Slots();
                for (auto n : { L"Offset", L"Offset.X", L"Offset.Y" }) c->root.StopAnimation(n);
                layer_.Children().Remove(c->root); layer_.Children().InsertAtTop(c->root);
                for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c->root, n, 1.045f, .7f, 50);
                Ghost(true, c->x, c->y, c->w, c->h);
            }
        }
        if (drag_) { DragTo(p); return 0; }
        int on = -1;
        if (int side = press_ < 0 ? EdgeAt(p, &on) : 0) { off(); Grip(on, side); return 0; }
        auto* c = Hit(p);
        int z = ZoneAt(c, p), cell = c ? CellAt(*c, p) : -1;
        hover(z, c ? c->uid : -1, cell);
        Grip(c && !c->popup && !edit_ && !g_cfg.style.lock ? c->uid : -1, 0);
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        if (g_test && press_ >= 0) return 0;
        if (!drag_ && !lift_.on && !pull_.side) { off(); Grip(-1, 0); g_gfx.Spring(light_, L"On", 0, 1, 120); }
        return 0;
    case WM_SETCURSOR: { POINT q; GetCursorPos(&q); ScreenToClient(h, &q); SetCursor(LoadCursorW(nullptr, Cursor(q, false))); return TRUE; }
    case WM_LBUTTONDOWN: {
        int on = -1;
        if (int side = EdgeAt(p, &on)) {                  // 按在边上：拉大小
            auto* e = At(on);
            press_ = on; pressZoneId_ = 0; pressCell_ = -1; p0_ = p; held_ = false;
            pull_ = { side, p, e->x, e->y, e->w, e->h, { on, e->gx, e->gy, e->gw, e->gh } };
            pull_.now = pull_.s; base_ = Slots();
            off(); Grip(on, side);
            if (!remote_ && !g_test) SetCapture(h);
            return 0;
        }
        auto* c = Hit(p);
        press_ = c ? c->uid : -1; p0_ = p; held_ = false;
        int z = ZoneAt(c, p);
        pressZoneId_ = z < 0 ? 0 : zones_[z].id;    // 重绘后 zones_ 的顺序可能改变
        pressCell_ = c ? CellAt(*c, p) : -1;
        pressPath_ = pressCell_ < 0 ? L"" : c->cells[pressCell_].path;
        if (!c) {
            if (std::any_of(cards_.begin(), cards_.end(), [](auto& x) { return x.popup; })) ClosePopup();
            else if (edit_ && !remote_) SetEdit(false);
            else if (!remote_ && menuOwner_) desktop::Activate(menuOwner_);
            return 0;
        }
        if (!remote_ && !g_test) SetCapture(h);
        grow(press_, pressCell_, .9f, 1, 30);
        if (c->kind == Boxes && c->size == S && !c->popup && !edit_) for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c->root, n, .96f, 1, 30);
        if (!edit_ && !c->popup) SetTimer(h, T_HOLD, 650, nullptr);
        return 0;
    }
    case WM_CAPTURECHANGED: case WM_LBUTTONUP: {
        KillTimer(h, T_HOLD);
        if (press_ < 0) return 0;
        int uid = press_, z = pressZoneId_, cell = pressCell_;
        bool was = drag_, up = m == WM_LBUTTONUP, held = held_;
        press_ = pressCell_ = -1; pressZoneId_ = 0; drag_ = held_ = false;
        if (up && !remote_ && !g_test) ReleaseCapture();
        if (lift_.on) { LiftEnd(p, up); return 0; }
        if (pull_.side) {
            if (!up) { Apply(base_); pull_.side = 0; Ghost(false); Rebuild(); }
            else SizeEnd();
            return 0;
        }
        auto* c = At(uid);
        if (!c) return 0;
        if (was) {
            for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c->root, n, 1, .6f, 55);
            KillTimer(h, T_CALM);
            Jiggle(*c);
            Ghost(false);
            if (!up) Apply(base_);
            Layout(true);
            if (up) SavePlaces();
            Changed();
            return 0;
        }
        if (!c->popup && !edit_) for (auto n : { L"Scale.X", L"Scale.Y" }) g_gfx.Spring(c->root, n, 1, .55f, 50);
        if (held) return 0;
        if (cell >= 0) {
            grow(uid, cell, 1, .4f, 50);
            hotCell_ = hotCard_ = -1;
            if (up && !remote_ && CellAt(*c, p) == cell && c->cells[cell].path == pressPath_) ClickBoxFile(*c, cell, p, w);
        } else if (up && z && Hit(p) == c) {
            int now = ZoneAt(c, p);
            if (now >= 0 && zones_[now].id == z) { Zone copy = zones_[now]; Do(copy, p); auto* n = Hit(p); hover(ZoneAt(n, p), -1, -1); }
        }
        else if (up && c->kind == Boxes && c->size == S && !c->popup && !edit_ && Hit(p) == c) Open(*c);
        return 0;
    }
    case WM_RBUTTONUP:
        if (auto* c = Hit(p)) { bool r = remote_; Menu(*c, CellAt(*c, p), p); remote_ = r; }
        else if (!remote_) {
            ClosePopup();
            if (edit_) SetEdit(false);
            if (menuOwner_) BackgroundMenu(p);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        if (selecting_) return 0;
        POINT q = p; if (!remote_) ScreenToClient(h, &q);
        auto* c = Hit(q);
        int d = GET_WHEEL_DELTA_WPARAM(w);
        if (!c) {
            if (menuOwner_ && pages_ > 1 && !selecting_) {
                page_ = (page_ + (d > 0 ? pages_ - 1 : 1)) % pages_;
                selected_.clear(); anchor_.clear(); DrawSurface();
            }
            return 0;
        }
        Kind k = c->kind;
        if (k == Boxes) { if (!lift_.on) off(); Scroll(*c, c->scroll - (float)d); }
        if (k == Calendar && c->size != S) { calShift_ += d > 0 ? -1 : 1; Fill(Calendar); }
        if (k == Todo) { todoTop_ += d > 0 ? -1 : 1; Fill(Todo); }
        if (k == Music) { bool mu; g_sound.SetLevel(g_sound.Level(&mu) + d / 120.f * .02f); }
        if (k == Focus && focus_.Idle(g_cfg.focusMin)) { g_cfg.focusMin = std::clamp(g_cfg.focusMin + (d > 0 ? 5 : -5), 5, 180); focus_.Reset(g_cfg.focusMin); UpdateFocus(); g_cfg.SaveDesk(); }
        return 0;
    }
    case WM_DROPFILES: Drop((HDROP)w); return 0;
    case WM_CTLCOLOREDIT: return AskColor((HDC)w);
    case WM_WAVE: if (waving_) Wave(); return 0;
    case WM_ICON: {
        if ((int)w != gen_) return 0;
        decltype(readyIcons_) icons;
        { std::lock_guard guard(imageLock_); icons.swap(readyIcons_); }
        for (auto& [path, pixels] : icons) {
            auto& f = files_[path];
            f.icon = g_gfx.Brush(pixels);
            for (auto& q : tiles_) if (q.path == path) q.icon.Brush(f.icon);
            for (auto& c : cards_) for (auto& q : c.cells) if (q.path == path) q.icon.Brush(f.icon);
        }
        if (l) { iconsBusy_ = false; LoadIcons(); }     // 工作期间可能又有新入口
        return 0;
    }
    case WM_LUM: {
        mapBusy_ = false;
        vector<BYTE> result;
        { std::lock_guard guard(imageLock_); result.swap(readyMap_); }
        if (!result.empty()) { TakeMap(std::move(result)); Rejudge(); }
        return 0;
    }
    case WM_INK: Rejudge(); return 0;
    case desktop::refresh: RefreshItems(); return 0;
    case desktop::key:
        if (selecting_) { if (w == VK_ESCAPE) EndSelection(false, {}); return 0; }
        if (!BoxKey(w) && menuOwner_ && !g_cfg.oldIcons) SurfaceKey(w);
        return 0;
    case desktop::pasteBox: if (g_cfg.FindBox((int)w)) PasteAt(p, (int)w); return 0;
    case desktop::edit: {
        wstring name; name.swap(rename_);
        if ((menuOwner_ || boxOwner_) && !name.empty()) RenameFile(name);
        return 0;
    }
    case WM_FILES: SetTimer(h, T_SCAN, 700, nullptr); return 0;
    case WM_TIMER:
        if (w == T_DISMISS && g_cfg.oldIcons && !desktop::Busy() && !remote_ && press_ < 0 && !GetCapture() &&
            (GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0)) {
            POINT at{}; DWORD pid = 0;
            if (GetCursorPos(&at) && GetWindowThreadProcessId(WindowFromPoint(at), &pid) && pid != GetCurrentProcessId()) {
                ClosePopup(); if (edit_) SetEdit(false);
            }
        }
        if (w == T_PERF && visible_) {
            PerfUpdate(false);
            if (inkPending_) Rejudge(); // WM_LUM / WM_INK 已处理正常情况，只补上操作期间暂缓的更新
            if (++beat_ % 5 == 0 && !drag_ && !lift_.on && press_ < 0 && !selecting_ && !pull_.side) Sample();
        }
        if (w == T_SEC) Seconds();
        if (w == T_SCAN) { if (lift_.on || press_ >= 0) return 0; KillTimer(h, w); Blink(true); RefreshItems(); }
        if (w == T_CALM) { KillTimer(h, w); if (lift_.on) g_gfx.Spring(lift_.v, L"RotationAngleInDegrees", 0, .4f, 80); else if (auto* c = At(press_); c && drag_) g_gfx.Spring(c->root, L"RotationAngleInDegrees", 0, .4f, 80); }
        if (w == T_EDGE) { if (auto* c = At(lift_.over); c && lift_.on && edge_) { Scroll(*c, c->scroll + edge_ * 26); SetTimer(h, w, 60, nullptr); LiftTo(lift_.p); } else KillTimer(h, w); }
        if (w == T_HOLD) { KillTimer(h, w); if (press_ >= 0 && !drag_ && !lift_.on) { grow(press_, pressCell_, 1, .6f, 50); held_ = true; pressCell_ = -1; pressZoneId_ = 0; SetEdit(true); held_ = false; } }   // 长按：进入调整，接着就能拖
        if (w == T_DROP) { KillTimer(h, w); if (dying_) { top_.Children().Remove(dying_); dying_ = nullptr; } }
        if (w == T_FOCUS && focus_.Running()) UpdateFocus();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
