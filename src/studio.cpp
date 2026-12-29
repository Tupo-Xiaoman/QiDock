// 桌面工作台：在一个窗口里摆桌面、换玻璃、管收纳盒。
#include "studio.h"
#include <shellapi.h>

using winrt::Windows::UI::Color;
extern bool g_test;
static const wchar_t* kIcons = L"Segoe Fluent Icons";
static const wchar_t* kNum = L"Segoe UI Variable Display";
static const float kW = 1060, kH = 716, kSide = 208, kX = 236, kBody = 796;
enum { WM_AGAIN = WM_APP + 30 };
static Color Col(uint32_t v) { return { (BYTE)(v >> 24), (BYTE)(v >> 16), (BYTE)(v >> 8), (BYTE)v }; }
static uint32_t Accent() { return kAccents[g_cfg.style.accent]; }

Studio::Studio(StudioHost host, const MonitorInfo& m, Look look, HWND owner, UINT closed) : host_(std::move(host)), look_(look), owner_(owner), closed_(closed) {
    static bool reg = [] {
        WNDCLASSW w{};
        w.hInstance = GetModuleHandleW(nullptr);
        w.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        w.lpfnWndProc = Proc;
        w.lpszClassName = L"QiStudio";
        return RegisterClassW(&w) != 0;
    }();
    (void)reg;
    int w = m.rc.right - m.rc.left, h = m.rc.bottom - m.rc.top;
    s_ = std::min({ m.dpi / 96.f * (m.dpi == 96 && h >= 1300 ? 1.12f : 1.f), w * .92f / kW, h * .86f / kH });
    int cw = (int)P(kW), ch = (int)P(kH);
    hwnd_ = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_APPWINDOW, L"QiStudio", L"桌面工作台", WS_POPUP | WS_CAPTION | WS_MINIMIZEBOX,
        m.rc.left + (w - cw) / 2, m.rc.top + (h - ch) / 2, cw, ch, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    BOOL dark = look_.dark;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DWORD round = 2, back = 3 /* 亚克力 */;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof round);
    MARGINS mg{ -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd_, &mg);
    auto& c = g_gfx.comp;
    target_ = g_gfx.Target(hwnd_);
    DwmSetWindowAttribute(hwnd_, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &back, sizeof back);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
    root_ = c.CreateContainerVisual();
    target_.Root(root_);
    auto wash = c.CreateSpriteVisual();                 // 亚克力上再铺一层底色，字才稳
    wash.Size({ (float)cw, (float)ch });
    wash.Brush(c.CreateColorBrush(Col(look_.dark ? 0x9A17191E : 0x8CF3F5F8)));
    if (look_.solid) wash.Brush(c.CreateColorBrush(Col(look_.dark ? 0xFF1D1F24 : 0xFFF3F5F8)));
    root_.Children().InsertAtTop(wash);
    side_ = c.CreateContainerVisual();
    side_.Size({ P(kSide), (float)ch });
    root_.Children().InsertAtTop(side_);
    Box(0, 0, kSide, kH, 0, look_.dark ? 0x12FFFFFF : 0x66FFFFFF, side_);
    // 左上角两个圆点：关闭、最小化
    uint32_t dots[] = { 0xFFFF5F57, 0xFFFEBC2E };
    for (int i = 0; i < 2; i++) {
        Put(side_, MakeRound((int)P(13), (int)P(13), P(13) / 2, dots[i]), P(20 + i * 22.f), P(20));
        Spot d{ { (LONG)P(15 + i * 22.f), (LONG)P(14), (LONG)P(37 + i * 22.f), (LONG)P(40) } };
        d.click = [this, i] { if (i) ShowWindow(hwnd_, SW_MINIMIZE); else PostMessageW(hwnd_, WM_CLOSE, 0, 0); };
        nav_.push_back(d);
    }
    to_ = side_;
    Text(L"桌面工作台", 19, FW_SEMIBOLD, Ink(), 22, 74);
    pill_ = Box(12, 104, kSide - 24, 42, 13, look_.dark ? 0x2AFFFFFF : 0xE6FFFFFF, side_);
    const wchar_t* ic[] = { L"\xE8A9", L"\xE790", L"\xE8B7", L"\xE7F4", L"\xE713" };
    const wchar_t* nm[] = { L"摆放", L"风格", L"收纳盒", L"Dock 和灵动岛", L"其他" };
    for (int i = 0; i < 5; i++) {
        float y = 104 + i * 48.f;
        auto g = MakeText(ic[i], 17 * s_, FW_NORMAL, Ink(225), 100, kIcons);
        Put(side_, g, P(39) - g.w / 2.f, P(y + 21) - g.h / 2.f);
        Text(nm[i], 14.5f, FW_MEDIUM, Ink(235), 60, y + 20.5f);
        Spot d{ { (LONG)P(12), (LONG)P(y), (LONG)P(kSide - 12), (LONG)P(y + 42) } };
        d.click = [this, i] { boxTop_ = 0; Go(i); };
        nav_.push_back(d);
    }
    Scene();
    Go(0);
    ShowWindow(hwnd_, g_test ? SW_SHOWNOACTIVATE : SW_SHOW);
    if (!g_test) SetForegroundWindow(hwnd_);
}
Studio::~Studio() {
    DeskGone();
    for (auto& t : thumbs_) Gfx::Free(t);
    Gfx::Free(wall_);
    if (target_) { target_.Root(nullptr); target_.Close(); }
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    if (IsWindow(hwnd_)) DestroyWindow(hwnd_);
}
void Studio::DeskGone() { if (auto* d = host_.desk()) { d->SetEdit(false); d->Watch(false); } }
void Studio::Scene() {                                 // 给“玻璃”小样用的真壁纸
    auto* d = host_.desk();
    HWND p = FindWindowW(L"Progman", nullptr);
    if (!d || !p) return;
    RECT r; GetWindowRect(p, &r);
    auto m = d->Monitor().rc;
    scene_ = g_gfx.comp.CreateContainerVisual();
    SIZE z{ (LONG)P(480), (LONG)P(480.f * (m.bottom - m.top) / (m.right - m.left)) };
    scene_.Size({ (float)z.cx, (float)z.cy });
    wall_ = g_gfx.MakeThumb(hwnd_, p, { m.left - r.left, m.top - r.top, m.right - r.left, m.bottom - r.top }, z);
    if (wall_.visual) scene_.Children().InsertAtTop(wall_.visual);
}
void Studio::Refresh() { if (!dirty_) { dirty_ = true; PostMessageW(hwnd_, WM_AGAIN, 0, 0); } }

// ---- 控件 ----
wuc::SpriteVisual Studio::Put(wuc::ContainerVisual const& to, const Bitmap32& b, float x, float y) {
    auto v = g_gfx.comp.CreateSpriteVisual();
    v.Size({ (float)b.w, (float)b.h });
    v.Offset({ std::round(x), std::round(y), 0 });
    v.Brush(g_gfx.Brush(b));
    to.Children().InsertAtTop(v);
    return v;
}
wuc::SpriteVisual Studio::Text(const wstring& t, float px, int weight, uint32_t argb, float x, float y, int align, float maxW, const wchar_t* font) {
    auto b = MakeText(t.empty() ? L" " : t, px * s_, weight, argb, (int)(maxW * s_), font ? font : L"Microsoft YaHei UI");
    textW_ = b.w / s_;
    return Put(to_, b, x * s_ - (align == 1 ? b.w / 2.f : align == 2 ? (float)b.w : 0.f), y * s_ - b.h / 2.f);
}
wuc::SpriteVisual Studio::Box(float x, float y, float w, float h, float r, uint32_t argb, wuc::ContainerVisual to) {
    auto& c = g_gfx.comp;
    auto v = c.CreateSpriteVisual();
    v.Offset({ P(x), P(y), 0 }); v.Size({ P(w), P(h) });
    if (r > 0) {
        int n = 2 * (int)std::ceil(P(r)) + 2;
        auto g = c.CreateNineGridBrush();
        g.Source(g_gfx.Brush(MakeRound(n, n, P(r), argb))); g.SetInsets(std::ceil(P(r)));
        v.Brush(g);
    } else v.Brush(c.CreateColorBrush(Col(argb)));
    (to ? to : to_).Children().InsertAtTop(v);
    return v;
}
void Studio::Tap(float x, float y, float w, float h, float r, std::function<void()> f) {
    Spot d{ { (LONG)P(x), (LONG)P(y), (LONG)P(x + w), (LONG)P(y + h) }, std::move(f) };
    d.hot = Box(x, y, w, h, r, look_.dark ? 0x1CFFFFFF : 0x12000000);
    d.hot.Opacity(0);
    spots_.push_back(d);
}
void Studio::Button(const wstring& t, float x, float y, float w, bool strong, std::function<void()> f) {
    Box(x, y, w, 36, 11, strong ? Accent() : Face());
    Text(t, 14, FW_MEDIUM, strong ? 0xFFFFFFFF : Ink(235), x + w / 2, y + 17.5f, 1, w - 12);
    Tap(x, y, w, 36, 11, std::move(f));
}
void Studio::Toggle(float x, float y, bool on, std::function<void(bool)> f) {
    Box(x, y, 44, 26, 13, look_.dark ? 0x30FFFFFF : 0x24000000);
    auto lit = Box(x, y, 44, 26, 13, Accent());
    lit.Opacity(on ? 1.f : 0.f);
    auto knob = Box(x + (on ? 21.f : 3.f), y + 3, 20, 20, 10, 0xFFFFFFFF);
    auto st = std::make_shared<bool>(on);
    float a = P(x + 3), b = P(x + 21);
    Spot d{ { (LONG)P(x - 6), (LONG)P(y - 6), (LONG)P(x + 50), (LONG)P(y + 32) } };
    d.click = [=] { *st = !*st; g_gfx.Spring(knob, L"Offset.X", *st ? b : a, .72f, 46); g_gfx.Fade(lit, *st ? 1.f : 0.f, 180); f(*st); };
    spots_.push_back(d);
}
void Studio::Row(const wstring& t, const wstring& sub, float y, bool on, std::function<void(bool)> f) {
    Box(kX, y, kBody, 62, 15, Face());
    Text(t, 15, FW_MEDIUM, Ink(), kX + 20, sub.empty() ? y + 30 : y + 21);
    if (!sub.empty()) Text(sub, 12.5f, FW_NORMAL, Ink(160), kX + 20, y + 42);
    Toggle(kX + kBody - 64, y + 18, on, std::move(f));
}
void Studio::Segment(float x, float y, float w, const vector<wstring>& v, int now, std::function<void(int)> f) {
    float d = (w - 6) / v.size();
    Box(x, y, w, 32, 10, look_.dark ? 0x1CFFFFFF : 0x14000000);
    auto p = Box(x + 3 + now * d, y + 3, d, 26, 8, look_.dark ? 0x46FFFFFF : 0xFFFFFFFF);
    p.Opacity(now >= 0 ? 1.f : 0.f);
    for (int i = 0; i < (int)v.size(); i++) {
        Text(v[i], 13, FW_MEDIUM, Ink(230), x + 3 + (i + .5f) * d, y + 15.5f, 1, d - 4);
        Spot k{ { (LONG)P(x + 3 + i * d), (LONG)P(y), (LONG)P(x + 3 + (i + 1) * d), (LONG)P(y + 32) } };
        float at = P(x + 3 + i * d);
        k.click = [=] { p.Opacity(1); g_gfx.Spring(p, L"Offset.X", at, .8f, 44); f(i); };
        spots_.push_back(k);
    }
}
void Studio::Slider(const wstring& t, float x, float y, float w, int lo, int hi, int now, const wchar_t* unit, std::function<void(int, bool)> f) {
    Text(t, 14, FW_MEDIUM, Ink(235), x, y);
    auto num = std::make_shared<wuc::SpriteVisual>(Text(std::to_wstring(now) + unit, 13, FW_NORMAL, Ink(170), x + w, y, 2, 100, kNum));
    float ty = y + 26, v = (now - lo) / (float)(hi - lo);
    Box(x, ty - 3, w, 6, 3, look_.dark ? 0x30FFFFFF : 0x20000000);
    auto fill = Box(x, ty - 3, std::max(6.f, w * v), 6, 3, Accent());
    auto knob = Put(to_, MakeHalo(MakeRound((int)P(20), (int)P(20), P(20) / 2, 0xFFFFFFFF), (int)P(5), .4f), P(x + (w - 20) * v) - P(5), P(ty - 10) - P(5));
    Spot d{ { (LONG)P(x), (LONG)P(ty - 14), (LONG)P(x + w), (LONG)P(ty + 14) } };
    auto last = std::make_shared<int>(now);
    wuc::ContainerVisual to = to_;
    d.slide = [=, this](float q, bool done) {
        int n = lo + (int)std::round(q * (hi - lo));
        if (n != *last) {
            *last = n;
            float z = (n - lo) / (float)(hi - lo);
            fill.Size({ P(std::max(6.f, w * z)), fill.Size().y });
            knob.Offset({ P(x + (w - 20) * z) - P(5), knob.Offset().y, 0 });
            if (*num && (*num).Parent()) (*num).Parent().Children().Remove(*num);
            auto keep = to_; to_ = to;
            *num = Text(std::to_wstring(n) + unit, 13, FW_NORMAL, Ink(170), x + w, y, 2, 100, kNum);
            to_ = keep;
            f(n, false);
        }
        if (done) f(n, true);
    };
    spots_.push_back(d);
}
void Studio::Pane(float x, float y, float w, float h, float r, RECT from) {        // 真桌面的实时画面：壁纸一层、卡片一层
    auto* d = host_.desk();
    HWND pm = FindWindowW(L"Progman", nullptr);
    auto& c = g_gfx.comp;
    auto v = c.CreateContainerVisual();
    v.Offset({ P(x), P(y), 0 }); v.Size({ P(w), P(h) });
    auto k = c.CreateRectangleClip(0, 0, P(w), P(h));
    float2 rr{ P(r), P(r) };
    k.TopLeftRadius(rr); k.TopRightRadius(rr); k.BottomLeftRadius(rr); k.BottomRightRadius(rr);
    v.Clip(k);
    to_.Children().InsertAtTop(v);
    if (!d || !pm) return;
    RECT pr; GetWindowRect(pm, &pr);
    auto m = d->Monitor().rc;
    int dx = m.left - pr.left, dy = m.top - pr.top;
    SIZE z{ (LONG)P(w), (LONG)P(h) };
    for (auto t : { g_gfx.MakeThumb(hwnd_, pm, { from.left + dx, from.top + dy, from.right + dx, from.bottom + dy }, z), g_gfx.MakeThumb(hwnd_, d->Window(), from, z) }) {
        if (t.visual) v.Children().InsertAtTop(t.visual);
        thumbs_.push_back(t);
    }
}

// ---- 页面 ----
void Studio::Head(const wchar_t* t, const wchar_t* sub) {
    Text(t, 25, FW_SEMIBOLD, Ink(), kX, 46);
    Text(sub, 13.5f, FW_NORMAL, Ink(165), kX, 78);
}
void Studio::Go(int page) {
    bool turn = page != page_ || !body_;
    page_ = page;
    if (turn || GetTickCount64() > confirmUntil_) { sure_ = false; confirmBox_ = -1; }
    if (auto* d = host_.desk()) { if (page && d->Editing()) d->SetEdit(false); d->Watch(page < 2); }
    for (auto& t : thumbs_) Gfx::Free(t);
    thumbs_.clear(); spots_.clear();
    map_ = {}; hot_ = press_ = -1; mapDown_ = false;
    if (body_) root_.Children().Remove(body_);
    body_ = g_gfx.comp.CreateContainerVisual();
    body_.Size({ P(kW), P(kH) });
    root_.Children().InsertAtTop(body_);
    to_ = body_;
    switch (page) { case 0: PageDesk(); break; case 1: PageStyle(); break; case 2: PageBoxes(); break; case 3: PageDock(); break; default: PageMore(); }
    g_gfx.Spring(pill_, L"Offset.Y", P(104 + page * 48.f), .8f, 46);
    if (turn) { body_.Opacity(0); g_gfx.Fade(body_, 1, 200); body_.Offset({ 0, P(10), 0 }); g_gfx.Spring(body_, L"Offset.Y", 0, 1, 50); }
}

void Studio::PageDesk() {
    auto* d = host_.desk();
    Head(L"摆放", L"下面就是你的桌面。拖卡片换位置，拉卡片的边改大小，拖图标换盒子；真桌面会跟着变。");
    if (!d) {
        Text(L"桌面卡片现在是关着的。", 15, FW_NORMAL, Ink(200), kX, 150);
        Button(L"打开桌面卡片", kX, 176, 150, true, [this] { g_cfg.desk = true; g_cfg.SaveDesk(); host_.rebuild(); });
        return;
    }
    SIZE e = d->Extent();
    float h = kBody * e.cy / e.cx, w = kBody, x = kX, room = 446;
    if (h > room) { w = kBody * room / h; h = room; x = kX + (kBody - w) / 2; }
    Box(x - 1, 100 - 1, w + 2, h + 2, 17, look_.dark ? 0x38FFFFFF : 0x30000000);
    mapFrom_ = { 0, 0, e.cx, e.cy };
    Pane(x, 100, w, h, 16, mapFrom_);
    map_ = { (LONG)P(x), (LONG)P(100), (LONG)P(x + w), (LONG)P(100 + h) };
    // 组件架：点一下放上去，再点一下拿下来
    const wchar_t* ic[] = { L"\xE823", L"\xE787", L"", L"\xE8D6", L"\xE9D9", L"\xE73A", L"\xE916", L"\xE81C" };
    float y = 100 + h + 16, bw = 82, gap = (kBody - 8 * bw) / 7;
    int n = 0;
    auto tile = [&](const wchar_t* g, const wchar_t* name, bool on, std::function<void()> f) {
        float bx = kX + n++ * (bw + gap);
        Box(bx, y, bw, 74, 15, on ? Accent() : Face());
        auto b = MakeText(g, 20 * s_, FW_NORMAL, on ? 0xFFFFFFFF : Ink(220), 100, kIcons);
        Put(to_, b, P(bx + bw / 2) - b.w / 2.f, P(y + 27) - b.h / 2.f);
        Text(name, 12.5f, FW_MEDIUM, on ? 0xFFFFFFFF : Ink(220), bx + bw / 2, y + 54, 1, bw - 4);
        Tap(bx, y, bw, 74, 15, std::move(f));
    };
    for (int k = 0; k < Desk::Kinds; k++) if (k != Desk::Boxes)
        tile(ic[k], Desk::Name(k), d->Has(k), [this, k] { if (auto* q = host_.desk()) { if (q->Has(k)) q->Remove(k); else q->Add(k); } });
    tile(L"\xE8F4", L"加收纳盒", false, [this] { if (auto* q = host_.desk()) q->NewBox(L"新盒子"); });
    y += 86;
    if (y + 36 < kH - 6) {
        Button(d->Editing() ? L"完成" : L"拿掉 / 改大小", kX, y, 148, d->Editing(), [this] { if (auto* q = host_.desk()) q->SetEdit(!q->Editing()); });
        Button(sure_ ? L"确定重置？" : L"摆回默认", kX + 160, y, 112, false, [this] {
            if (!sure_ || GetTickCount64() > confirmUntil_) {
                sure_ = true; confirmUntil_ = GetTickCount64() + 4000;
                SetTimer(hwnd_, 1, 4010, nullptr); Refresh(); return;
            }
            sure_ = false;
            if (auto* q = host_.desk()) q->Reset();
            Refresh();
        });
        Text(L"锁住位置", 14, FW_MEDIUM, Ink(230), kX + kBody - 58, y + 17.5f, 2);
        Toggle(kX + kBody - 46, y + 5, g_cfg.style.lock, [this](bool on) {
            g_cfg.style.lock = on;
            g_cfg.SaveStyle();
            if (auto* q = host_.desk()) { if (on && q->Editing()) q->SetEdit(false); q->Rebuild(); }
        });
    }
}

void Studio::PageStyle() {
    auto* d = host_.desk();
    auto& s = g_cfg.style;
    Head(L"风格", L"先挑一种玻璃，再慢慢调。右边是你真实桌面的左上角，边调边看。");
    const float w = 440;
    struct { const wchar_t* name; int clear, blur, ink, rim, radius; } pre[] = {
        { L"清透", 78, 3, 0, 100, 32 }, { L"水晶", 100, 0, 0, 100, 32 }, { L"磨砂", 46, 24, 0, 60, 34 }, { L"墨玉", 20, 16, 1, 45, 28 }, { L"奶白", 14, 22, 2, 60, 38 } };
    auto live = [this](bool full) { if (auto* q = host_.desk()) { if (full) q->Rebuild(); else q->Tint(); } };
    for (int i = 0; i < 5; i++) {
        auto& p = pre[i];
        const float bw = 80, x = kX + i * 90.f, y = 102;
        bool on = s.clear == p.clear && s.blur == p.blur && s.ink == p.ink;
        if (on) Box(x - 3, y - 3, bw + 6, 66, 16, Accent());
        auto& c = g_gfx.comp;
        auto pane = [&](float dx, float dy, float pw, float ph, float r, bool glass) {     // 用真壁纸和真玻璃做小样
            auto v = c.CreateSpriteVisual();
            v.Offset({ P(x + dx), P(y + dy), 0 }); v.Size({ P(pw), P(ph) });
            auto vs = c.CreateVisualSurface();
            vs.SourceVisual(scene_); vs.SourceSize({ P(pw), P(ph) }); vs.SourceOffset({ P(40 + i * 76.f + dx), P(70 + dy) });
            auto raw = c.CreateSurfaceBrush(vs);
            bool day = p.ink == 2 || (!p.ink && d && d->Day());
            float t = p.clear / 100.f;
            if (glass) v.Brush(Soften(raw, p.blur * .5f, 1.3f, day ? .22f + .42f * t : .28f + .46f * t, day ? .76f - .44f * t : .06f * (1 - t))); else v.Brush(raw);
            auto k = c.CreateRectangleClip(0, 0, P(pw), P(ph)); float2 rr{ P(r), P(r) };
            k.TopLeftRadius(rr); k.TopRightRadius(rr); k.BottomLeftRadius(rr); k.BottomRightRadius(rr);
            v.Clip(k);
            to_.Children().InsertAtTop(v);
            return day;
        };
        if (scene_) {
            pane(0, 0, bw, 60, 13, false);
            bool day = pane(12, 11, bw - 24, 38, 10, true);
            auto rim = c.CreateNineGridBrush(); rim.Source(g_gfx.Brush(MakeRim(s_ * .7f, P(10), false))); rim.SetInsets(std::ceil(P(10)));
            auto rv = c.CreateSpriteVisual(); rv.Offset({ P(x + 12), P(y + 11), 0 }); rv.Size({ P(bw - 24), P(38) }); rv.Brush(rim); rv.Opacity(p.rim / 100.f);
            to_.Children().InsertAtTop(rv);
            Text(L"Aa", 16, FW_SEMIBOLD, day ? 0xFF14171C : 0xFFFFFFFF, x + bw / 2, y + 29, 1, 60, kNum);
        }
        Text(p.name, 13, on ? FW_SEMIBOLD : FW_NORMAL, Ink(on ? 255 : 200), x + bw / 2, y + 78, 1);
        Tap(x, y, bw, 60, 13, [this, p, live] { auto& s = g_cfg.style; s.clear = p.clear; s.blur = p.blur; s.ink = p.ink; s.rim = p.rim; s.radius = p.radius; g_cfg.SaveStyle(); live(true); Refresh(); });
    }
    auto bind = [live](int Config::Style::* f, bool full) {
        return [=](int v, bool done) { g_cfg.style.*f = v; if (!full) live(false); if (done) { g_cfg.SaveStyle(); if (full || f == &Config::Style::radius) live(true); } };
    };
    float y = 218;
    Slider(L"通透", kX, y, w, 0, 100, s.clear, L"%", bind(&Config::Style::clear, false));
    Slider(L"模糊", kX, y + 56, w, 0, 40, s.blur, L"", bind(&Config::Style::blur, false));
    Slider(L"圆角", kX, y + 112, w, 8, 56, s.radius, L"", bind(&Config::Style::radius, false));
    Slider(L"亮边", kX, y + 168, w, 0, 100, std::min(100, s.rim), L"%", bind(&Config::Style::rim, false));
    Slider(L"整体大小", kX, y + 224, w, 75, 125, s.scale, L"%", bind(&Config::Style::scale, true));
    y += 284;
    Text(L"文字", 14, FW_MEDIUM, Ink(235), kX, y + 15);
    Segment(kX + 60, y, 240, { L"跟着壁纸", L"白字", L"黑字" }, s.ink, [live](int i) { g_cfg.style.ink = i; g_cfg.SaveStyle(); live(true); });
    y += 48;
    Text(L"颜色", 14, FW_MEDIUM, Ink(235), kX, y + 15);
    for (int i = 0; i < 8; i++) {
        float x = kX + 62 + i * 38.f;
        if (i == s.accent) Box(x - 3, y + 1, 30, 30, 15, Ink(90));
        Put(to_, MakeRound((int)P(24), (int)P(24), P(24) / 2, kAccents[i]), P(x), P(y + 4));
        Tap(x - 3, y + 1, 30, 30, 15, [this, i, live] { g_cfg.style.accent = i; g_cfg.SaveStyle(); live(true); Refresh(); });
    }
    y += 48;
    Text(L"时钟", 14, FW_MEDIUM, Ink(235), kX, y + 15);
    Segment(kX + 60, y, 300, { L"手写", L"粗体", L"衬线", L"汉字" }, s.clock, [live](int i) { g_cfg.style.clock = i; g_cfg.SaveStyle(); live(true); });
    if (d) {
        SIZE e = d->Extent();
        const float pw = kBody - w - 36, ph = 566;
        LONG fw = std::min<LONG>(e.cx, (LONG)(e.cx * .205f)), fh = std::min<LONG>(e.cy, (LONG)(fw * ph / pw));
        Box(kX + w + 35, 101, pw + 2, ph + 2, 17, look_.dark ? 0x38FFFFFF : 0x30000000);
        Pane(kX + w + 36, 102, pw, ph, 16, { 0, 0, fw, fh });
    }
}

void Studio::PageBoxes() {
    auto* d = host_.desk();
    Head(L"收纳盒", L"想分几个分几个。桌面上直接拖图标就能换盒子，拖到空白处会新建一个。文件本身不会动。");
    auto& v = g_cfg.boxes;
    const int room = 8;
    boxTop_ = std::clamp(boxTop_, 0, std::max(0, (int)v.size() - room));
    float y = 104;
    for (int i = boxTop_; i < std::min((int)v.size(), boxTop_ + room); i++, y += 58) {
        int id = v[i].id, uid = 100 + id;
        Box(kX, y, kBody, 50, 14, Face());
        Tap(kX + 8, y + 6, 224, 38, 10, [this, id] { if (auto* q = host_.desk()) q->RenameBox(id); });
        Text(v[i].name, 15, FW_SEMIBOLD, Ink(), kX + 20, y + 24.5f, 0, 130);
        float tw = textW_;
        Text(std::to_wstring(host_.desk() ? host_.desk()->Shown(id).size() : v[i].items.size()) + L" 个", 12.5f, FW_NORMAL, Ink(160), kX + 30 + tw, y + 25);
        bool in = g_cfg.view.collect && g_cfg.inbox == id;
        if (in) Box(kX + 246, y + 10, 118, 30, 10, (Accent() & 0xFFFFFF) | 0x33000000);
        Text(in ? L"关闭自动收纳" : L"自动收纳新文件", 12.5f, FW_NORMAL, Ink(in ? 240 : 140), kX + 305, y + 24.5f, 1);
        Tap(kX + 246, y + 10, 118, 30, 10, [this, id, in] {
            int prev = g_cfg.inbox; bool was = g_cfg.view.collect;
            g_cfg.inbox = id; g_cfg.view.collect = !in;
            if (!g_cfg.SaveBoxes(false, true)) { g_cfg.inbox = prev; g_cfg.view.collect = was; }
            Refresh();
        });
        int now = d ? d->SizeOf(uid) : -1;
        Segment(kX + 384, y + 9, 200, { L"小", L"中", L"大", L"长" }, now, [this, uid](int s) { if (auto* q = host_.desk()) { if (q->Has(uid)) q->Resize(uid, s); else q->Add(uid, s); } });
        if (v.size() > 1) Button(confirmBox_ == id ? L"确认？" : L"删掉", kX + kBody - 84, y + 7, 72, false, [this, id] {
            if (confirmBox_ != id || GetTickCount64() > confirmUntil_) {
                confirmBox_ = id; confirmUntil_ = GetTickCount64() + 4000;
                SetTimer(hwnd_, 1, 4010, nullptr);
            } else {
                confirmBox_ = -1;
                if (auto* q = host_.desk()) q->DeleteBox(id);
            }
            Refresh();
        });
        else Text(L"最后一个", 12.5f, FW_NORMAL, Ink(150), kX + kBody - 48, y + 25, 1);
    }
    if ((int)v.size() > room) Text(L"滚动滚轮看其余 " + std::to_wstring(v.size() - room) + L" 个", 12.5f, FW_NORMAL, Ink(150), kX + kBody, 78, 2);
    y = kH - 118;
    Button(L"＋ 新建盒子", kX, y, 130, true, [this] { if (auto* q = host_.desk()) { q->NewBox(L"新盒子"); boxTop_ = 9999; } });
    Button(L"仅检查新增图标", kX + 142, y, 158, false, [this] {
        if (auto* q = host_.desk()) q->RefreshItems();
    });
    Text(L"图标下面显示名字", 14, FW_MEDIUM, Ink(230), kX + kBody - 58, y + 17.5f, 2);
    Toggle(kX + kBody - 46, y + 5, g_cfg.style.names, [this](bool on) { g_cfg.style.names = on; g_cfg.SaveStyle(); if (auto* q = host_.desk()) q->Rebuild(); });
    Text(L"新图标追加到指定盒子的末尾。已分好的图标保持原位，找不到文件时也会保留入口。", 12.5f, FW_NORMAL, Ink(150), kX, y + 62);
}

void Studio::PageDock() {
    Head(L"Dock 和灵动岛", L"底部的图标栏、右下角的时间，还有屏幕顶上的小黑条。");
    Box(kX, 104, kBody, 78, 15, Face());
    Slider(L"Dock 图标大小", kX + 20, 128, kBody - 40, 36, 72, g_cfg.size, L"", [this](int v, bool done) { g_cfg.size = v; if (done) { g_cfg.Save(); host_.rebuild(); } });
    float y = 192;
    auto row = [&](const wchar_t* t, const wchar_t* s, bool on, std::function<void(bool)> f) { Row(t, s, y, on, std::move(f)); y += 70; };
    row(L"Dock 一直显示", L"关掉的话，有窗口挡着时它会自己躲开，鼠标碰屏幕底边再出来", g_cfg.alwaysShow, [this](bool v) { g_cfg.alwaysShow = v; g_cfg.Save(); host_.rebuild(); });
    row(L"灵动岛", L"换歌、调音量、插拔电源时会变大提醒", g_cfg.style.island, [this](bool v) { g_cfg.style.island = v; g_cfg.SaveStyle(); host_.rebuild(); });
    row(L"音浪", L"接通电源并开启动画时，音柱会跟着音乐跳动", g_cfg.style.wave, [this](bool v) { g_cfg.style.wave = v; g_cfg.SaveStyle(); if (auto* d = host_.desk()) d->MediaChanged(); });
    row(L"跟着鼠标的光", L"鼠标划过时，玻璃边缘会亮起来", g_cfg.style.light, [this](bool v) { g_cfg.style.light = v; g_cfg.SaveStyle(); if (auto* d = host_.desk()) d->Rebuild(); });
    Box(kX, y, kBody, 62, 15, Face());
    Text(L"右下角的时间和系统图标", 15, FW_MEDIUM, Ink(), kX + 20, y + 21);
    Text(L"时间、网络、声音、电量、输入法和后台图标", 12.5f, FW_NORMAL, Ink(160), kX + 20, y + 42);
    Segment(kX + kBody - 264, y + 15, 250, { L"一直在", L"让开窗口", L"不要" }, (g_cfg.style.tray + 2) % 3, [this](int i) { g_cfg.style.tray = (i + 1) % 3; g_cfg.SaveStyle(); host_.rebuild(); });
    y += 70;
    row(L"QiDock 简版面板", L"默认使用 Windows 原生界面。打开此项会替换开始、搜索、快捷设置和日历", g_cfg.style.customPanels,
        [](bool v) { g_cfg.style.customPanels = v; if (!g_cfg.SaveStyle()) g_cfg.style.customPanels = !v; });
}
void Studio::PageMore() {
    Head(L"其他", L"开关和恢复。");
    float y = 104;
    auto row = [&](const wchar_t* t, const wchar_t* s, bool on, std::function<void(bool)> f) { Row(t, s, y, on, std::move(f)); y += 70; };
    row(L"开机自动启动", L"", host_.autostart(), [this](bool) { host_.flipAutostart(); });
    row(L"桌面卡片", L"关掉就只剩 Dock 和灵动岛", g_cfg.desk, [this](bool v) { g_cfg.desk = v; g_cfg.SaveDesk(); host_.rebuild(); });
    row(L"Windows 原生桌面", L"关闭使用完整 QiDock 桌面。两种模式都保留卡片和 Dock", g_cfg.oldIcons, [this](bool v) {
        if (auto* d = host_.desk()) d->SetNative(v);
        else { g_cfg.oldIcons = v; if (!g_cfg.SaveDesk()) g_cfg.oldIcons = !v; }
    });
    Button(L"退出，恢复原来的 Windows 桌面", kX, y + 10, 260, false, [this] { host_.quit(); });
}

// ---- 窗口 ----
int Studio::SpotAt(POINT p) {
    for (int i = 0; i < (int)nav_.size(); i++) if (PtInRect(&nav_[i].rc, p)) return 1000 + i;
    for (int i = (int)spots_.size() - 1; i >= 0; i--) if (PtInRect(&spots_[i].rc, p)) return i;
    return -1;
}
LRESULT CALLBACK Studio::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* v = (Studio*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCALCSIZE && w) return 0;                // 不要系统标题栏，整块都是自己的
    if (m == WM_NCACTIVATE) return DefWindowProcW(h, m, TRUE, l);      // 失去焦点时玻璃也不变灰
    if (v && v->hwnd_) return v->On(m, w, l);
    return DefWindowProcW(h, m, w, l);
}
LRESULT Studio::On(UINT m, WPARAM w, LPARAM l) {
    POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    auto over = [&](POINT q) { return page_ == 0 && PtInRect(&map_, q); };
    auto ToDesk = [&](POINT q) { return POINT{ (LONG)((q.x - map_.left) * (mapFrom_.right / (float)(map_.right - map_.left))), (LONG)((q.y - map_.top) * (mapFrom_.bottom / (float)(map_.bottom - map_.top))) }; };
    auto pass = [&](UINT msg, POINT q, WPARAM ww) {       // 小桌面上的一点换算成真桌面上的一点
        if (auto* d = host_.desk()) d->Mouse(msg, ToDesk(q), ww);
    };
    auto slide = [&](bool done) { if (press_ >= 0 && press_ < (int)spots_.size()) { auto f = spots_[press_].slide; auto r = spots_[press_].rc; if (f) f(std::clamp((p.x - r.left - P(10)) / (r.right - r.left - P(20)), 0.f, 1.f), done); } };
    switch (m) {
    case WM_NCHITTEST: {
        ScreenToClient(hwnd_, &p);
        return p.y < P(96) && SpotAt(p) < 0 ? HTCAPTION : HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        if (g_test && !(w & 0x8000)) return 0;            // 自动测试时不受真鼠标影响
        if (!tracking_) { TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, hwnd_, 0 }; if (!g_test) TrackMouseEvent(&t); tracking_ = true; }
        if (mapDown_ || (press_ < 0 && over(p))) { pass(WM_MOUSEMOVE, p, w); }
        if (press_ >= 0) { slide(false); return 0; }
        int i = SpotAt(p);
        if (i >= 1000) i = -1;
        if (i != hot_) {
            if (hot_ >= 0 && hot_ < (int)spots_.size() && spots_[hot_].hot) g_gfx.Fade(spots_[hot_].hot, 0, 160);
            if (i >= 0 && spots_[i].hot) g_gfx.Fade(spots_[i].hot, 1, 90);
            hot_ = i;
        }
        return 0;
    }
    case WM_MOUSELEAVE: tracking_ = false; if (hot_ >= 0 && hot_ < (int)spots_.size() && spots_[hot_].hot) g_gfx.Fade(spots_[hot_].hot, 0, 160); hot_ = -1; if (page_ == 0 && !mapDown_) pass(WM_MOUSELEAVE, p, 0); return 0;
    case WM_LBUTTONDOWN:
        mapDown_ = over(p);
        press_ = mapDown_ ? -1 : SpotAt(p);
        if (!g_test && (mapDown_ || press_ >= 0)) SetCapture(hwnd_);
        if (mapDown_) { pass(m, p, w); return 0; }
        slide(false);
        return 0;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED: {
        bool up = m == WM_LBUTTONUP;
        if (mapDown_) { mapDown_ = false; pass(m, p, w); if (up && !g_test) ReleaseCapture(); if (dirty_) PostMessageW(hwnd_, WM_AGAIN, 0, 0); return 0; }
        if (press_ < 0) { if (up && GetCapture() == hwnd_) ReleaseCapture(); return 0; }
        int i = press_;
        if (up) slide(true);
        press_ = -1;
        if (up && !g_test) ReleaseCapture();
        if (dirty_) PostMessageW(hwnd_, WM_AGAIN, 0, 0);
        if (up && i == SpotAt(p)) {
            auto f = i >= 1000 ? nav_[i - 1000].click : i < (int)spots_.size() ? spots_[i].click : nullptr;     // 先拷一份，点完这一页可能就重画了
            if (f) f();
        }
        return 0;
    }
    case WM_SETCURSOR: {
        POINT q; GetCursorPos(&q); ScreenToClient(hwnd_, &q);
        auto* d = host_.desk();
        if (LOWORD(l) != HTCLIENT || !d || !over(q)) break;
        SetCursor(LoadCursorW(nullptr, d->Cursor(ToDesk(q), true)));
        return TRUE;
    }
    case WM_RBUTTONUP: if (over(p)) pass(m, p, w); return 0;
    case WM_MOUSEWHEEL: {
        if (mapDown_ || press_ >= 0) return 0;
        ScreenToClient(hwnd_, &p);
        if (over(p)) pass(m, p, w);
        if (page_ == 2) { boxTop_ += GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1; Go(2); }
        return 0;
    }
    case WM_TIMER:
        if (w != 1) break;
        KillTimer(hwnd_, 1);
        if (sure_ || confirmBox_ >= 0) { sure_ = false; confirmBox_ = -1; Refresh(); }
        return 0;
    case WM_AGAIN:       // 操作中只保留脏标记，松手或失去捕获后再刷新一次
        if (dirty_ && !mapDown_ && press_ < 0) { dirty_ = false; Go(page_); }
        return 0;
    case WM_CTLCOLOREDIT: return AskColor((HDC)w);
    case WM_KEYDOWN: if (w == VK_ESCAPE) PostMessageW(hwnd_, WM_CLOSE, 0, 0); return 0;
    case WM_EXITSIZEMOVE: case WM_SIZE: if (host_.moved) host_.moved(); break;
    case WM_CLOSE: PostMessageW(owner_, closed_, 0, 0); return 0;       // 由主程序来释放
    }
    return DefWindowProcW(hwnd_, m, w, l);
}
