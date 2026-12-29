// 灵动岛：平时是一颗小胶囊，有事时长大一点提醒你，鼠标移上去展开成面板。
#include "island.h"

using winrt::Windows::Foundation::TimeSpan;
extern bool g_test;
static TimeSpan Ms(int ms) { return std::chrono::duration_cast<TimeSpan>(std::chrono::milliseconds(ms)); }
static const wchar_t* kIcons = L"Segoe Fluent Icons";
static const wchar_t* kNum = L"Segoe UI Variable Display";
enum { T_OPEN = 1, T_CLOSE, T_TOAST };
enum { B_PREV = 1, B_PLAY, B_NEXT, B_MUTE, B_QUICK, B_NOTIFY, B_TRAY };

// 优先用自己画的图形，画不了的再用系统图标字体
static Bitmap32 Glyph(const wchar_t* g, float size, uint32_t color) {
    auto b = DrawGlyph(g[0], (int)(size + .5f), color);
    return b.px.empty() ? MakeText(g, size, FW_NORMAL, color, 200, kIcons) : b;
}
static wstring Clock() {
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t b[16]; swprintf_s(b, L"%d:%02d", t.wHour, t.wMinute);
    return b;
}
static wstring Date() {
    SYSTEMTIME t; GetLocalTime(&t);
    const wchar_t* wk[] = { L"日", L"一", L"二", L"三", L"四", L"五", L"六" };
    wchar_t b[32]; swprintf_s(b, L"%d月%d日  周%s", t.wMonth, t.wDay, wk[t.wDayOfWeek]);
    return b;
}
static int Battery(bool* charging) {
    SYSTEM_POWER_STATUS p{};
    GetSystemPowerStatus(&p);
    *charging = p.ACLineStatus == 1;
    return (p.BatteryFlag & 128) || p.BatteryLifePercent > 100 ? -1 : p.BatteryLifePercent;
}
static const wchar_t* VolGlyph(float v, bool mute) { return mute || v < .005f ? L"\xE74F" : v < .34f ? L"\xE993" : v < .67f ? L"\xE994" : L"\xE995"; }

Island::Island(const MonitorInfo& m, Look look) : mon_(m), look_(look) {
    static bool reg = [] {
        WNDCLASSW w{};
        w.hInstance = GetModuleHandleW(nullptr);
        w.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        w.lpfnWndProc = Proc;
        w.lpszClassName = L"QiIslandInput";
        RegisterClassW(&w);
        w.lpfnWndProc = DefWindowProcW;
        w.lpszClassName = L"QiIslandVisual";
        return RegisterClassW(&w) != 0;
    }();
    (void)reg;
    s_ = m.dpi / 96.f;
    W_ = (int)(460 * s_); H_ = (int)(320 * s_);
    int x = (m.rc.left + m.rc.right - W_) / 2;
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
    visual_ = CreateWindowExW(ex | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"QiIslandVisual", L"", WS_POPUP, x, m.rc.top, W_, H_, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    input_ = CreateWindowExW(ex, L"QiIslandInput", L"QiIsland", WS_POPUP, x, m.rc.top, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    auto& c = g_gfx.comp;
    target_ = g_gfx.Target(visual_);
    slide_ = c.CreateContainerVisual();
    slide_.Size({ (float)W_, (float)H_ });
    target_.Root(slide_);
    p_ = c.CreatePropertySet();
    p_.InsertScalar(L"W", 20 * s_); p_.InsertScalar(L"H", 5 * s_); p_.InsertScalar(L"R", 2 * s_); p_.InsertScalar(L"Y", 0);

    // 黑色主体：宽、高、圆角都用弹簧动画，形变才像一滴水
    body_ = c.CreateContainerVisual();
    auto ex1 = [&](const wstring& e) { return g_gfx.Expr(e, { { L"p", p_ } }); };
    body_.StartAnimation(L"Offset.X", ex1(std::to_wstring(W_ / 2.f) + L"-p.W*0.5"));
    body_.StartAnimation(L"Offset.Y", ex1(L"p.Y"));
    body_.StartAnimation(L"Size.X", ex1(L"p.W"));
    body_.StartAnimation(L"Size.Y", ex1(L"p.H"));
    auto shape = c.CreateRoundedRectangleGeometry();
    shape.StartAnimation(L"Size", ex1(L"Vector2(p.W,p.H)"));
    shape.StartAnimation(L"CornerRadius", ex1(L"Vector2(p.R,p.R)"));
    body_.Clip(c.CreateGeometricClip(shape));
    auto bg = c.CreateSpriteVisual();
    bg.RelativeSizeAdjustment({ 1, 1 });
    auto grad = c.CreateLinearGradientBrush();
    grad.StartPoint({ 0, 0 }); grad.EndPoint({ 0, 1 });
    grad.ColorStops().Append(c.CreateColorGradientStop(0, { 255, 0, 0, 0 }));
    grad.ColorStops().Append(c.CreateColorGradientStop(1, { 255, 4, 4, 5 }));
    bg.Brush(grad);
    body_.Children().InsertAtTop(bg);
    slide_.Children().InsertAtTop(body_);
    // 一圈很细的亮边，在深色画面上也看得出轮廓
    auto geo = c.CreateRoundedRectangleGeometry();
    geo.StartAnimation(L"Size", ex1(L"Vector2(p.W-1,p.H-1)"));
    geo.StartAnimation(L"CornerRadius", ex1(L"Vector2(p.R,p.R)"));
    geo.Offset({ .5f, .5f });
    auto shp = c.CreateSpriteShape(geo);
    shp.StrokeThickness(1);
    shp.StrokeBrush(c.CreateColorBrush({ 20, 255, 255, 255 }));
    auto sv = c.CreateShapeVisual();
    sv.Size({ (float)W_, (float)H_ });
    sv.Shapes().Append(shp);
    sv.StartAnimation(L"Offset.X", ex1(std::to_wstring(W_ / 2.f) + L"-p.W*0.5"));
    sv.StartAnimation(L"Offset.Y", ex1(L"p.Y"));
    slide_.Children().InsertAtTop(sv);

    media_ = g_sound.Media();
    lastTrack_ = media_.title;
    ShowWindow(visual_, SW_SHOWNA);
    state_ = Sliver;
    Go(Idle);
}

Island::~Island() {
    if (target_) { target_.Root(nullptr); target_.Close(); }
    SetWindowLongPtrW(input_, GWLP_USERDATA, 0);
    DestroyWindow(input_);
    DestroyWindow(visual_);
}

wuc::SpriteVisual Island::Put(wuc::ContainerVisual const& to, const Bitmap32& b, float x, float y) {
    auto v = g_gfx.comp.CreateSpriteVisual();
    v.Size({ (float)b.w, (float)b.h });
    v.Offset({ std::round(x), std::round(y), 0 });
    v.Brush(g_gfx.Brush(b));
    to.Children().InsertAtTop(v);
    return v;
}

void Island::Resize(float w, float h, float r) {
    w_ = w; h_ = h;
    const float d = .84f;
    g_gfx.Spring(p_, L"W", w, d, 58);
    g_gfx.Spring(p_, L"H", h, .88f, 58);
    g_gfx.Spring(p_, L"R", r, 1, 58);
    g_gfx.Spring(p_, L"Y", state_ == Sliver ? -1 * s_ : 6 * s_, .95f, 58);
    Place();
}

void Island::Place() {
    if (full_) { ShowWindow(input_, SW_HIDE); return; }
    int cx = (mon_.rc.left + mon_.rc.right) / 2;
    float top = state_ == Sliver ? 0 : 6 * s_;
    int h = state_ == Sliver ? (int)(4 * s_) : (int)(top + h_);
    SetWindowPos(input_, HWND_TOPMOST, cx - (int)(w_ / 2), mon_.rc.top, (int)w_, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Island::AddButton(int id, const wchar_t* glyph, float cx, float cy, float size, float box, uint32_t plate) {
    if (plate) Put(content_, MakeRound((int)box, (int)box, box / 2, plate), cx - box / 2, cy - box / 2);
    Button b{ id, { (LONG)(cx - box / 2), (LONG)(cy - box / 2), (LONG)(cx + box / 2), (LONG)(cy + box / 2) } };
    b.hot = Put(content_, MakeRound((int)box, (int)box, box / 2, 0x30FFFFFF), cx - box / 2, cy - box / 2);
    b.hot.Opacity(0);
    auto t = Glyph(glyph, size, 0xFFFFFFFF);
    Put(content_, t, cx - t.w / 2.f, cy - t.h / 2.f);
    btns_.push_back(b);
}

void Island::UpdateVolumeBar(float v) {
    if (volFill_) volFill_.Size({ std::max(1.f, (vol_.right - vol_.left) * std::clamp(v, 0.f, 1.f)), volFill_.Size().y });
}

void Island::Render(State st) {
    auto& c = g_gfx.comp;
    if (content_) {                                      // 旧内容淡出，新内容淡入
        auto old = content_;
        auto batch = c.CreateScopedBatch(wuc::CompositionBatchTypes::Animation);
        g_gfx.Fade(old, 0, 110);
        batch.End();
        auto body = body_;
        batch.Completed([old, body](auto&&, auto&&) { if (old.Parent()) body.Children().Remove(old); });
    }
    btns_.clear(); hot_ = -1; volFill_ = volText_ = nullptr; vol_ = {};
    content_ = c.CreateContainerVisual();
    content_.Opacity(0);
    float w = 0, h = 0, r = 0;
    const float s = s_;
    bool music = media_.has && (st == Open || media_.playing);
    auto bars = [&](float x, float cy) {                 // 三根跳动的音柱
        auto br = c.CreateColorBrush({ 255, 92, 220, 150 });
        for (int i = 0; i < 3; i++) {
            auto b = c.CreateSpriteVisual();
            float bh = 12 * s;
            b.Size({ 2.5f * s, bh });
            b.CenterPoint({ 0, bh / 2, 0 });
            b.Offset({ x + i * 4.5f * s, cy - bh / 2, 0 });
            b.Brush(br);
            b.Scale({ 1, .3f, 1 });
            if (media_.playing && !look_.battery && look_.animate) {
                auto a = c.CreateScalarKeyFrameAnimation();
                float k[3][4] = { { .35f, .9f, .5f, .35f }, { .8f, .4f, 1, .8f }, { .5f, .75f, .3f, .5f } };
                for (int j = 0; j < 4; j++) a.InsertKeyFrame(j / 3.f, k[i][j]);
                a.Duration(Ms(900 + i * 130));
                a.IterationBehavior(wuc::AnimationIterationBehavior::Forever);
                b.StartAnimation(L"Scale.Y", a);
            }
            content_.Children().InsertAtTop(b);
        }
    };

    if (st == Sliver) { w = 88 * s; h = 6 * s; r = 3 * s; }
    if (st == Idle) {
        auto t = MakeText(Clock(), 14 * s, FW_SEMIBOLD, 0xFFFFFFFF, 200, kNum);
        h = 30 * s; r = h / 2;
        w = music ? 172 * s : 92 * s;
        Put(content_, t, (w - t.w) / 2, (h - t.h) / 2);
        if (music) {
            float a = 20 * s;
            Bitmap32 art = RoundPicture(media_.art, (int)a, 5 * s);
            if (art.px.empty()) art = Glyph(L"\xEC4F", 14 * s, 0xFFFFFFFF);
            Put(content_, art, 8 * s, (h - art.h) / 2);
            bars(w - 24 * s, h / 2);
        }
    }
    if (st == Toast) {
        auto g = Glyph(toast_.glyph.c_str(), 19 * s, toast_.color);
        auto t = MakeText(toast_.text, 13.5f * s, FW_SEMIBOLD, 0xFFFFFFFF, (int)(260 * s));
        h = 40 * s; r = h / 2;
        float bar = toast_.bar >= 0 ? 110 * s : 0;
        w = 18 * s + g.w + 10 * s + t.w + 18 * s + (bar ? bar + 12 * s : 0);
        w = std::max(w, 170 * s);
        Put(content_, g, 16 * s, (h - g.h) / 2);
        if (bar) {
            float x = 16 * s + g.w + 12 * s, bh = 5 * s;
            Put(content_, MakeRound((int)bar, (int)bh, bh / 2, 0x40FFFFFF), x, (h - bh) / 2);
            if (toast_.bar > .005f) Put(content_, MakeRound(std::max((int)bh, (int)(bar * toast_.bar)), (int)bh, bh / 2, toast_.color), x, (h - bh) / 2);
        }
        Put(content_, t, w - 18 * s - t.w, (h - t.h) / 2);
    }
    if (st == Open) {
        // 比例照 iPhone 上展开的样子：大圆角，内容离边够远，封面圆角与外框平行
        w = 376 * s; r = 40 * s;
        float y = 20 * s, px = 24 * s;
        if (music) {
            float a = 60 * s;
            Bitmap32 art = RoundPicture(media_.art, (int)a, 14 * s);
            if (art.px.empty()) {
                art = MakeRound((int)a, (int)a, 14 * s, 0xFF1C1C1E);
                auto n = Glyph(L"\xEC4F", 26 * s, 0xFF8E8E93);
                Blit(art, n, (art.w - n.w) / 2, (art.h - n.h) / 2);
            }
            Put(content_, art, px - 4 * s, y);
            float tx = px + a + 10 * s, mw = w - tx - px - 22 * s;
            auto t1 = MakeText(media_.title, 15.5f * s, FW_SEMIBOLD, 0xFFFFFFFF, (int)mw);
            bool who = !media_.artist.empty();
            Put(content_, t1, tx, y + (who ? 8 * s : (a - t1.h) / 2));
            if (who) Put(content_, MakeText(media_.artist, 13.5f * s, FW_NORMAL, 0xFF8E8E93, (int)mw), tx, y + 32 * s);
            bars(w - px - 12 * s, y + a / 2);
            float by = y + a;
            if (media_.len > 1) {                        // 歌曲进度：交给系统匀速推进，程序不用每秒刷新
                double now = std::clamp(media_.pos + (media_.playing ? (GetTickCount64() - media_.at) / 1000. : 0.), 0., media_.len);
                float pw = w - 2 * px, ph = 6 * s, py = by + 18 * s;
                auto bar = c.CreateContainerVisual();
                bar.Offset({ px, py, 0 });
                bar.Size({ pw, ph });
                auto k = c.CreateRectangleClip();
                k.Right(pw); k.Bottom(ph);
                float2 q{ ph / 2, ph / 2 };
                k.TopLeftRadius(q); k.TopRightRadius(q); k.BottomLeftRadius(q); k.BottomRightRadius(q);
                bar.Clip(k);
                auto back = c.CreateSpriteVisual(), run = c.CreateSpriteVisual();
                back.Size({ pw, ph }); back.Brush(c.CreateColorBrush({ 60, 255, 255, 255 }));
                run.Size({ (float)(pw * now / media_.len), ph }); run.Brush(c.CreateColorBrush({ 235, 255, 255, 255 }));
                if (media_.playing && media_.len - now > .5) {
                    auto an = c.CreateScalarKeyFrameAnimation();
                    an.InsertKeyFrame(1, pw, c.CreateLinearEasingFunction());
                    an.Duration(Ms((int)((media_.len - now) * 1000)));
                    run.StartAnimation(L"Size.X", an);
                }
                bar.Children().InsertAtTop(back); bar.Children().InsertAtTop(run);
                content_.Children().InsertAtTop(bar);
                by = py + ph;
            }
            by += 34 * s;
            AddButton(B_PREV, L"\xF8AC", w / 2 - 76 * s, by, 26 * s, 46 * s);
            AddButton(B_PLAY, media_.playing ? L"\xF8AE" : L"\xF5B0", w / 2, by, 30 * s, 50 * s);
            AddButton(B_NEXT, L"\xF8AD", w / 2 + 76 * s, by, 26 * s, 46 * s);
            y = by + 32 * s;
        } else {
            auto t = MakeText(Clock(), 40 * s, FW_SEMIBOLD, 0xFFFFFFFF, 400, kNum);
            Put(content_, t, px, y - 8 * s);
            auto d = MakeText(Date(), 13.5f * s, FW_NORMAL, 0xFF8E8E93, 400);
            Put(content_, d, w - px - d.w, y + 14 * s);
            y += 56 * s;
        }
        // 音量条
        bool mute;
        float v = g_sound.Level(&mute);
        float cy = y + 12 * s;
        AddButton(B_MUTE, VolGlyph(v, mute), px + 9 * s, cy, 20 * s, 32 * s);
        vol_ = { (LONG)(px + 34 * s), (LONG)(cy - 12 * s), (LONG)(w - px), (LONG)(cy + 12 * s) };
        float vw = (float)(vol_.right - vol_.left), bh = 6 * s;
        auto track = c.CreateContainerVisual();
        track.Offset({ (float)vol_.left, cy - bh / 2, 0 });
        track.Size({ vw, bh });
        auto cl = c.CreateRectangleClip();
        cl.Right(vw); cl.Bottom(bh);
        float2 rr{ bh / 2, bh / 2 };
        cl.TopLeftRadius(rr); cl.TopRightRadius(rr); cl.BottomLeftRadius(rr); cl.BottomRightRadius(rr);
        track.Clip(cl);
        auto tb = c.CreateSpriteVisual();
        tb.Size({ vw, bh });
        tb.Brush(c.CreateColorBrush({ 60, 255, 255, 255 }));
        volFill_ = c.CreateSpriteVisual();
        volFill_.Size({ 0, bh });
        volFill_.Brush(c.CreateColorBrush({ 255, 255, 255, 255 }));
        track.Children().InsertAtTop(tb);
        track.Children().InsertAtTop(volFill_);
        content_.Children().InsertAtTop(track);
        UpdateVolumeBar(mute ? 0 : v);
        // 底部一排：时间/电量 + 系统功能入口
        float fy = cy + 40 * s;
        bool ch;
        int bat = Battery(&ch);
        wstring info = music ? Clock() : L"";
        if (bat >= 0) info += (info.empty() ? L"" : L"   ") + wstring(ch ? L"电源已接通 " : L"电池 ") + std::to_wstring(bat) + L"%";
        auto it = MakeText(info, 12.5f * s, FW_MEDIUM, bat >= 0 && bat <= 20 && !ch ? 0xFFFF8A7A : 0xFF8E8E93, (int)(200 * s));
        Put(content_, it, px, fy - it.h / 2.f);
        const uint32_t plate = 0xFF2C2C2E;
        AddButton(B_QUICK, L"\xE713", w - px - 95 * s, fy, 15 * s, 32 * s, plate);
        AddButton(B_NOTIFY, L"\xEA8F", w - px - 55 * s, fy, 16 * s, 32 * s, plate);
        AddButton(B_TRAY, L"\xE70E", w - px - 15 * s, fy, 16 * s, 32 * s, plate);
        h = fy + 36 * s;
    }
    content_.Size({ w, h });
    // 内容始终跟着胶囊的中心，形变时不会跑偏
    content_.StartAnimation(L"Offset.X", g_gfx.Expr(L"(p.W-" + std::to_wstring(w) + L")*0.5", { { L"p", p_ } }));
    body_.Children().InsertAtTop(content_);
    g_gfx.Fade(content_, 1, 200, st == Open ? 70 : 30);
    state_ = st;
    Resize(w, h, r);
}

void Island::Go(State s) {
    if (s == Idle && covered_) s = Sliver;
    Render(s);
}

void Island::Evaluate(const vector<HWND>& wins) {
    HWND fg = GetForegroundWindow();
    int cx = (mon_.rc.left + mon_.rc.right) / 2;
    RECT zone{ cx - (LONG)(90 * s_), mon_.rc.top, cx + (LONG)(90 * s_), mon_.rc.top + (LONG)(38 * s_) }, x;
    bool cov = false, full = false;
    for (HWND h : wins) {
        if (IsIconic(h)) continue;
        RECT r = FrameRect(h);
        if (IntersectRect(&x, &r, &zone)) cov = true;
        if (h == fg && r.left <= mon_.rc.left && r.top <= mon_.rc.top && r.right >= mon_.rc.right && r.bottom >= mon_.rc.bottom
            && !IsZoomed(h) && (GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) full = true;
    }
    if (full != full_) {
        full_ = full;
        g_gfx.Fade(slide_, full ? 0.f : 1.f, 180);
        Place();
    }
    if (cov != covered_) {
        covered_ = cov;
        if (state_ == Idle || state_ == Sliver) Go(Idle);
    }
}

void Island::Notify(const wchar_t* glyph, const wstring& text, float bar, uint32_t color, int ms) {
    if (state_ == Open || full_) return;
    toast_ = { glyph, text, bar, color, ms };
    Render(Toast);
    SetTimer(input_, T_TOAST, ms, nullptr);
}

void Island::MediaChanged() {
    MediaInfo m = g_sound.Media();
    bool same = m.has == media_.has && m.playing == media_.playing && m.title == media_.title && m.artist == media_.artist && m.art.w == media_.art.w && m.art.px == media_.art.px;
    double due = media_.pos + (media_.playing ? (GetTickCount64() - media_.at) / 1000. : 0.);
    if (state_ == Open && (std::abs(due - m.pos) > 2 || std::abs(m.len - media_.len) > 1)) same = false;   // 拖动了进度
    media_ = std::move(m);
    if (same) return;
    if (state_ == Open) { Render(Open); return; }
    if (media_.has && media_.playing && media_.title != lastTrack_) {
        lastTrack_ = media_.title;
        Notify(L"\xEC4F", media_.title + (media_.artist.empty() ? L"" : L" · " + media_.artist), -1, 0xFF5CDC96, 2600);
    } else if (state_ == Idle && !same) Render(Idle);
}

void Island::VolumeChanged() {
    bool mute;
    float v = g_sound.Level(&mute);
    if (state_ == Open) { if (!dragVol_) UpdateVolumeBar(mute ? 0 : v); return; }
    wchar_t b[16];
    swprintf_s(b, mute ? L"静音" : L"%d%%", (int)(v * 100 + .5f));
    Notify(VolGlyph(v, mute), b, mute ? 0 : v, 0xFFFFFFFF, 1400);
}

void Island::Tick() { if (state_ == Idle) Render(Idle); }

LRESULT CALLBACK Island::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* v = (Island*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (v && v->input_) return v->On(m, w, l);
    return DefWindowProcW(h, m, w, l);
}

LRESULT Island::On(UINT m, WPARAM w, LPARAM l) {
    HWND h = input_;
    POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) - (LONG)(6 * s_) };
    auto hit = [&] { for (int i = 0; i < (int)btns_.size(); i++) if (PtInRect(&btns_[i].rc, p)) return i; return -1; };
    auto setVol = [&] {
        float v = std::clamp((float)(p.x - vol_.left) / (vol_.right - vol_.left), 0.f, 1.f);
        g_sound.SetLevel(v);
        UpdateVolumeBar(v);
    };
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        POINT real; RECT mine;
        GetCursorPos(&real); GetWindowRect(h, &mine);
        if (!tracking_ && (!g_test || PtInRect(&mine, real))) {
            TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, h, 0 };
            tracking_ = TrackMouseEvent(&t);
        }
        KillTimer(h, T_CLOSE);
        if (state_ != Open) { if (!in_) SetTimer(h, T_OPEN, state_ == Sliver ? 240 : 160, nullptr); in_ = true; return 0; }
        in_ = true;
        if (dragVol_) { setVol(); return 0; }
        int i = hit();
        if (i != hot_) {
            if (hot_ >= 0) g_gfx.Fade(btns_[hot_].hot, 0, 140);
            if (i >= 0) g_gfx.Fade(btns_[i].hot, 1, 90);
            hot_ = i;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking_ = in_ = false;
        KillTimer(h, T_OPEN);
        if (state_ == Open && !dragVol_) SetTimer(h, T_CLOSE, 320, nullptr);
        return 0;
    case WM_LBUTTONDOWN:
        if (state_ != Open) { KillTimer(h, T_OPEN); Render(Open); return 0; }
        if (PtInRect(&vol_, p)) { dragVol_ = true; SetCapture(h); setVol(); }
        return 0;
    case WM_LBUTTONUP: {
        if (dragVol_) { dragVol_ = false; ReleaseCapture(); return 0; }
        int i = state_ == Open ? hit() : -1;
        if (i < 0) return 0;
        switch (btns_[i].id) {
        case B_PREV: g_sound.Command(-1); break;
        case B_PLAY: g_sound.Command(0); break;
        case B_NEXT: g_sound.Command(1); break;
        case B_MUTE: g_sound.ToggleMute(); Render(Open); break;
        case B_QUICK: Go(Idle); if (onAction) onAction(1); break;
        case B_NOTIFY: Go(Idle); if (onAction) onAction(2); break;
        case B_TRAY: Go(Idle); if (onAction) onAction(3); break;
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        bool mu;
        g_sound.SetLevel(g_sound.Level(&mu) + GET_WHEEL_DELTA_WPARAM(w) / 120.f * .02f);
        return 0;
    }
    case WM_TIMER:
        KillTimer(h, w);
        if (w == T_OPEN && in_) { KillTimer(h, T_TOAST); g_sound.Refresh(); Render(Open); }
        if (w == T_CLOSE && !in_ && state_ == Open) Go(Idle);
        if (w == T_TOAST && state_ == Toast) Go(Idle);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
