// 右下角：时间、网络、声音、电量、输入法、后台图标。
#include "tray.h"
#include <imm.h>
#include <shellapi.h>
#include <thread>

extern bool g_test;

static const wchar_t* kIcons = L"Segoe Fluent Icons";
enum { T_IME = 1, T_LOOK };
enum { WM_NET = WM_APP + 30 };

void NetWatch(HWND h, UINT msg, void** out);  // perf.cpp
void NetUnwatch(void* h);

Tray::Tray(const MonitorInfo& m, Look look) : mon_(m), look_(look) {
    static bool reg = [] {
        WNDCLASSW w{};
        w.hInstance = GetModuleHandleW(nullptr);
        w.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        w.lpfnWndProc = Proc;
        w.lpszClassName = L"QiTrayInput";
        RegisterClassW(&w);
        w.lpfnWndProc = DefWindowProcW;
        w.lpszClassName = L"QiTrayVisual";
        return RegisterClassW(&w) != 0;
    }();
    (void)reg;
    s_ = m.dpi / 96.f;
    W_ = (int)(360 * s_); H_ = (int)(48 * s_);
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
    visual_ = CreateWindowExW(ex | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"QiTrayVisual", L"", WS_POPUP, m.rc.right - W_, m.rc.bottom - H_, W_, H_, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    input_ = CreateWindowExW(ex, L"QiTrayInput", L"QiTray", WS_POPUP, m.rc.right - 1, m.rc.bottom - 1, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    target_ = g_gfx.Target(visual_);
    root_ = g_gfx.comp.CreateContainerVisual();
    root_.Size({ (float)W_, (float)H_ });
    root_.Opacity(0);
    target_.Root(root_);
    day_ = g_cfg.style.day;
    ShowWindow(visual_, SW_SHOWNA);
    NetWatch(input_, WM_NET, &watch_);
    AskNet();
    ReadIme();
    Render();
}
Tray::~Tray() {
    NetUnwatch(watch_);
    if (netWorker_.joinable()) { netWorker_.request_stop(); netWorker_.join(); }
    if (target_) { target_.Root(nullptr); target_.Close(); }
    SetWindowLongPtrW(input_, GWLP_USERDATA, 0);
    DestroyWindow(input_);
    DestroyWindow(visual_);
}
void Tray::AskNet() {
    if (querying_) { again_ = true; return; }
    querying_ = true;
    try {
        netWorker_ = std::jthread([h = input_](std::stop_token stop) {
            int state = NetState();
            if (!stop.stop_requested()) PostMessageW(h, WM_NET, 1, state);
        });
    } catch (...) { querying_ = false; }
}

// ---- 内容 ----
void Tray::Render() {
    auto& c = g_gfx.comp;
    if (body_) root_.Children().Remove(body_);
    body_ = c.CreateContainerVisual();
    body_.Size({ (float)W_, (float)H_ });
    root_.Children().InsertAtTop(body_);
    parts_.clear(); hot_ = -1;
    const float s = s_;
    const bool line = slim_;                                   // 一行
    const bool dark = plate_ ? look_.dark : !day_;             // 深底白字
    const uint32_t ink = dark ? 0xE0FFFFFF : 0xDC14171C;     // 比系统的淡一点，不抢眼
    const float h = std::round((line ? 22 : 40) * s), top = H_ - h - (line ? 0.f : std::round(5 * s)), cy = top + h / 2;
    auto put = [&](const Bitmap32& b, float x, float y) {
        auto v = c.CreateSpriteVisual();
        v.Size({ (float)b.w, (float)b.h });
        v.Offset({ std::round(x), std::round(y), 0 });
        v.Brush(g_gfx.Brush(b));
        body_.Children().InsertAtTop(v);
        return v;
    };
    auto text = [&](Bitmap32 b, float x, float y) {            // 没有底板时，白字下面垫一点影子
        int pad = 0;
        if (!plate_ && dark) { pad = (int)std::ceil(4 * s); b = MakeHalo(b, pad, .6f); }
        put(b, x - pad, y - pad);
    };
    struct Bit { Bitmap32 b; float dx, dy; };
    struct Cell { int id; float w; vector<Bit> v; };
    vector<Cell> cells;                                        // 从右到左
    {
        wchar_t t[64]{}, d[64]{};
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, t, 64);     // 跟着系统里设置的格式走
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, d, 64, nullptr);
        auto a = MakeText(t, (line ? 11.5f : 12.f) * s, FW_NORMAL, ink, 400, L"Segoe UI Variable Text");
        Cell k{ Notify, 0 };
        if (line) { k.w = (float)a.w; k.v.push_back({ a, 0, -a.h / 2.f }); }
        else {
            auto b = MakeText(d, 12 * s, FW_NORMAL, ink, 400, L"Segoe UI Variable Text");
            k.w = (float)std::max(a.w, b.w);
            k.v.push_back({ a, k.w - a.w, -8 * s - a.h / 2.f });
            k.v.push_back({ b, k.w - b.w, 8 * s - b.h / 2.f });
        }
        cells.push_back(k);
    }
    {
        Cell k{ Quick, 0 };
        const float px = (line ? 13 : 15) * s, gap = (line ? 6 : 8) * s;
        SYSTEM_POWER_STATUS p{};
        GetSystemPowerStatus(&p);
        bool mute; float v = g_sound.Level(&mute);
        vector<wchar_t> g;
        static const wchar_t net[] = { 0xF384, 0xE839, 0xE872, 0xE873, 0xE874, 0xE701 };
        g.push_back(net[std::clamp(net_, 0, 5)]);
        g.push_back(mute ? 0xE74F : v < .005f ? 0xE992 : v < .34f ? 0xE993 : v < .67f ? 0xE994 : 0xE995);
        if (!(p.BatteryFlag & 128) && p.BatteryLifePercent <= 100) {
            int i = std::clamp((p.BatteryLifePercent + 5) / 10, 0, 10);
            g.push_back((wchar_t)(p.ACLineStatus == 1 ? (i == 10 ? 0xEA93 : i == 9 ? 0xE83E : 0xE85A + i) : i == 10 ? 0xE83F : 0xE850 + i));
        }
        for (size_t i = 0; i < g.size(); i++) {
            bool low = i == 2 && p.ACLineStatus != 1 && p.BatteryLifePercent <= 20;
            auto b = MakeText(wstring(1, g[i]), px, FW_NORMAL, low ? 0xFFE9524A : ink, 100, kIcons);
            if (i) k.w += gap;
            k.v.push_back({ b, k.w, -b.h / 2.f });
            k.w += b.w;
        }
        cells.push_back(k);
    }
    if (!ime_.empty()) { auto b = MakeText(ime_, (line ? 11.5f : 13.f) * s, FW_NORMAL, ink, 100); cells.push_back({ Ime, (float)b.w, { { b, 0, -b.h / 2.f } } }); }
    { auto b = MakeText(L"\xE70E", (line ? 9.f : 10.5f) * s, FW_NORMAL, ink, 100, kIcons); cells.push_back({ More, (float)b.w, { { b, 0, -b.h / 2.f } } }); }

    const float pad = std::round((line ? 6 : 8) * s);
    float x = W_ - std::round((line ? 4 : 8) * s);
    float all = W_ - x;
    for (auto& k : cells) all += k.w + 2 * pad;
    all = std::ceil(all + (line ? 4 * s : 0));
    if (plate_) {                                              // 贴着右下角的小底板，只有左上角是圆的
        int w = (int)all, hh = (int)h, r = (int)(9 * s);
        auto b = MakeRound(w + r, hh + r, (float)r, look_.dark ? 0xDC1B1C20 : 0xE4F5F6F8), k = Bitmap32{ w, hh, vector<uint32_t>((size_t)w * hh) };
        for (int yy = 0; yy < hh; yy++) std::copy_n(&b.px[(size_t)yy * b.w], w, &k.px[(size_t)yy * w]);
        put(k, (float)W_ - w, top);
    }
    for (auto& k : cells) {
        float w = k.w + 2 * pad;
        x -= w;
        Part q{ k.id, { (LONG)x, (LONG)top, (LONG)(x + w), line ? H_ : (LONG)(top + h) } };
        q.hot = put(MakeRound((int)w, (int)(h - 2 * s), (line ? 4 : 6) * s, dark ? 0x26FFFFFF : 0x1C000000), x, top + s);
        q.hot.Opacity(0);
        parts_.push_back(q);
        for (auto& b : k.v) text(b.b, x + pad + b.dx, cy + b.dy);
    }
    wide_ = (int)all;
    seen_ = true;
    int in = shown_ ? wide_ : g_cfg.style.tray == 2 ? (int)(120 * s) : 0, ih = shown_ ? H_ - (int)top : 2;
    if (in && !full_) SetWindowPos(input_, HWND_TOPMOST, mon_.rc.right - in, mon_.rc.bottom - ih, in, ih, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else ShowWindow(input_, SW_HIDE);
}
void Tray::Show(bool on) {
    if (on == shown_) return;
    shown_ = on;
    g_gfx.Fade(root_, on ? 1.f : 0.f, on ? 180 : 140);
    if (on) { SetCoalescableTimer(input_, T_IME, 400, nullptr, 150); SetTimer(input_, T_LOOK, 10000, nullptr); } else { KillTimer(input_, T_IME); KillTimer(input_, T_LOOK); }
}

void Tray::Evaluate(const vector<HWND>& wins, LONG dockRight) {
    covered_ = false;
    bool full = false;
    HWND fg = GetForegroundWindow();
    RECT me{ mon_.rc.right - std::max(wide_, (int)(150 * s_)), mon_.rc.bottom - H_, mon_.rc.right, mon_.rc.bottom };
    for (HWND h : wins) {
        if (IsIconic(h)) continue;
        RECT r = FrameRect(h), x;
        if (IntersectRect(&x, &r, &me)) covered_ = true;
        if (h == fg && r.left <= mon_.rc.left && r.top <= mon_.rc.top && r.right >= mon_.rc.right && r.bottom >= mon_.rc.bottom
            && !IsZoomed(h) && (GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) full = true;       // 全屏游戏和视频
    }
    bool tight = dockRight > mon_.rc.right - (LONG)(270 * s_);                       // Dock 太长，两行的会碰到它
    bool plate = covered_, slim = covered_ || tight, was = shown_;
    full_ = full;
    if (!covered_) peek_ = false;
    Show(!full && !taskbar::Revealed() && (g_cfg.style.tray == 1 || !covered_ || peek_));
    bool redo = plate != plate_ || slim != slim_ || was != shown_ || !seen_;
    plate_ = plate; slim_ = slim;
    if (!covered_) { bool d = day_; Look1(); redo |= d != day_; }
    if (redo) Render();
    else if (shown_) SetWindowPos(input_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(visual_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
void Tray::Look1() {
    if (plate_) return;
    const int w = 256, y = mon_.rc.bottom - H_ - 3, x0 = mon_.rc.right - w;
    HDC s = GetDC(nullptr), m = CreateCompatibleDC(s);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -1, 1, 32, BI_RGB };
    uint32_t* px = nullptr;
    if (HBITMAP b = CreateDIBSection(m, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0)) {
        auto old = SelectObject(m, b);
        BitBlt(m, 0, 0, w, 1, s, x0, y, SRCCOPY); GdiFlush();
        float sum = 0; int n = 0;
        for (int i = 4; i < w; i += 8) {
            wchar_t c[16]{};
            GetClassNameW(GetAncestor(WindowFromPoint({ x0 + i, y }), GA_ROOT), c, 16);
            if (wcscmp(c, L"Progman") && wcscmp(c, L"WorkerW") && wcscmp(c, L"QiDeskInput")) continue;
            sum += (.299f * ((px[i] >> 16) & 255) + .587f * ((px[i] >> 8) & 255) + .114f * (px[i] & 255)) / 255; n++;
        }
        if (n > 8) day_ = sum / n > (day_ ? .52f : .60f);
        SelectObject(m, old); DeleteObject(b);
    }
    DeleteDC(m); ReleaseDC(nullptr, s);
}

// ---- 输入法是中文还是英文：系统没有通知，只能在用户真的动过键盘鼠标后问一下 ----
static HWND ImeWindow(DWORD* thread) {
    HWND fg = GetForegroundWindow();
    *thread = GetWindowThreadProcessId(fg, nullptr);
    GUITHREADINFO g{ sizeof g };
    if (*thread && GetGUIThreadInfo(*thread, &g) && g.hwndFocus) fg = g.hwndFocus;
    return fg ? ImmGetDefaultIMEWnd(fg) : nullptr;
}
static bool AskIme(HWND h, WPARAM what, LPARAM v, DWORD_PTR* r) { return SendMessageTimeoutW(h, WM_IME_CONTROL, what, v, SMTO_ABORTIFHUNG | SMTO_BLOCK, 40, r) != 0; }
bool Tray::ReadIme() {
    DWORD t;
    HWND h = ImeWindow(&t);
    wstring now = ime_;
    LANGID id = LOWORD(GetKeyboardLayout(t));
    if (t && id && PRIMARYLANGID(id) != LANG_CHINESE) { wchar_t b[16]{}; GetLocaleInfoW(id, LOCALE_SABBREVLANGNAME, b, 16); now = b; }
    else if (h) {
        DWORD_PTR open = 0, mode = 0;
        if (AskIme(h, 5 /* IMC_GETOPENSTATUS */, 0, &open) && AskIme(h, 1 /* IMC_GETCONVERSIONMODE */, 0, &mode)) now = open && (mode & 1) ? L"中" : L"英";
    }
    if (now.empty()) now = L"中";
    if (now == ime_) return false;
    ime_ = now;
    return true;
}
void Tray::FlipIme() {
    DWORD t; DWORD_PTR open = 0, mode = 0, r;
    HWND h = ImeWindow(&t);
    if (!h || !AskIme(h, 5, 0, &open) || !AskIme(h, 1, 0, &mode)) return;
    bool cn = open && (mode & 1);
    if (!open) AskIme(h, 6 /* IMC_SETOPENSTATUS */, 1, &r);
    AskIme(h, 2 /* IMC_SETCONVERSIONMODE */, cn ? mode & ~(DWORD_PTR)1 : mode | 1, &r);
    if (ReadIme()) Render();
}

// ---- 操作 ----
int Tray::At(POINT p) { for (int i = 0; i < (int)parts_.size(); i++) if (PtInRect(&parts_[i].rc, p)) return i; return -1; }
LRESULT CALLBACK Tray::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* v = (Tray*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (v && v->input_) return v->On(m, w, l);
    return DefWindowProcW(h, m, w, l);
}
LRESULT Tray::On(UINT m, WPARAM w, LPARAM l) {
    RECT r; GetClientRect(input_, &r);
    POINT p{ GET_X_LPARAM(l) + W_ - r.right, GET_Y_LPARAM(l) + H_ - r.bottom };        // 换成画面里的位置
    auto hover = [&](int i) {
        if (i == hot_) return;
        if (hot_ >= 0 && hot_ < (int)parts_.size()) g_gfx.Fade(parts_[hot_].hot, 0, 150);
        if (i >= 0) g_gfx.Fade(parts_[i].hot, 1, 80);
        hot_ = i;
    };
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
        if (!tracking_) { TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, input_, 0 }; if (!g_test) TrackMouseEvent(&t); tracking_ = true; }
        if (!shown_) { peek_ = true; Show(true); Render(); return 0; }      // 让开以后，鼠标碰到右下角的边再出来
        hover(At(p));
        return 0;
    case WM_MOUSELEAVE:
        tracking_ = false;
        hover(-1);
        if (peek_) { peek_ = false; if (covered_ && g_cfg.style.tray == 2) { Show(false); Render(); } }
        return 0;
    case WM_LBUTTONUP: {
        int i = At(p);
        if (i < 0) return 0;
        int id = parts_[i].id;
        if (id == Ime) { FlipIme(); return 0; }
        POINT at{ mon_.rc.right - W_ + (parts_[i].rc.left + parts_[i].rc.right) / 2, mon_.rc.bottom - H_ + parts_[i].rc.top - (LONG)(6 * s_) };
        if (onAction) onAction(id, at);
        return 0;
    }
    case WM_RBUTTONUP: {
        HMENU k = CreatePopupMenu();
        const wchar_t* t[] = { L"不要显示", L"一直待在这里", L"有窗口挡着时让开" };
        for (int i : { 1, 2, 0 }) AppendMenuW(k, MF_STRING | (g_cfg.style.tray == i ? MF_CHECKED : 0), 10 + i, t[i]);
        POINT q; GetCursorPos(&q);
        SetForegroundWindow(input_);
        int c = TrackPopupMenuEx(k, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_BOTTOMALIGN, q.x, q.y, input_, nullptr);
        PostMessageW(input_, WM_NULL, 0, 0);
        DestroyMenu(k);
        if (c >= 10 && c - 10 != g_cfg.style.tray) { g_cfg.style.tray = c - 10; g_cfg.SaveStyle(); if (onAction) onAction(Rebuild, q); }
        return 0;
    }
    case WM_MOUSEWHEEL: { bool mu; g_sound.SetLevel(g_sound.Level(&mu) + GET_WHEEL_DELTA_WPARAM(w) / 120.f * .02f); return 0; }
    case WM_NET:
        if (!w) { AskNet(); return 0; }
        querying_ = false;
        if (again_) { again_ = false; AskNet(); return 0; }
        if (net_ != (int)l) { net_ = (int)l; Render(); }
        return 0;
    case WM_TIMER:
        if (w == T_IME) {
            LASTINPUTINFO i{ sizeof i };
            GetLastInputInfo(&i);
            if (i.dwTime == lastInput_) return 0;
            lastInput_ = i.dwTime;
            if (hot_ < 0 && ReadIme()) Render();
        }
        if (w == T_LOOK) { bool d = day_; Look1(); if (d != day_) Render(); }
        return 0;
    }
    return DefWindowProcW(input_, m, w, l);
}
