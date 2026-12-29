// 每张卡片里面画什么。只有内容真的变了才重画那一小块；移动、发光、进度都交给系统合成器。
#include "widgets.h"

using winrt::Windows::Foundation::TimeSpan;
using winrt::Windows::UI::Color;
static TimeSpan Ms(int ms) { return std::chrono::duration_cast<TimeSpan>(std::chrono::milliseconds(ms)); }
static const wchar_t* kNum = L"Segoe UI Variable Display";
static const wchar_t* kIcons = L"Segoe Fluent Icons";
static const float kPadX = 24, kS = 192, kM = 400;
static Color Col(uint32_t v) { return { (BYTE)(v >> 24), (BYTE)(v >> 16), (BYTE)(v >> 8), (BYTE)v }; }
// 0 蓝 1 青 2 绿 3 黄 4 橙 5 红 6 粉 7 紫
const uint32_t kAccents[8] = { 0xFF2F7DF6, 0xFF14A8B8, 0xFF2EB872, 0xFFE0A21B, 0xFFF08A3C, 0xFFE9524A, 0xFFE8639B, 0xFF8465F0 };

// ---- 基本零件 ----
wuc::SpriteVisual Desk::Put(wuc::ContainerVisual const& to, const Bitmap32& b, float x, float y) {
    auto v = g_gfx.comp.CreateSpriteVisual();
    v.Size({ (float)b.w, (float)b.h });
    v.Offset({ std::round(x), std::round(y), 0 });
    v.Brush(g_gfx.Brush(b));
    to.Children().InsertAtTop(v);
    return v;
}
wuc::SpriteVisual Desk::Text(wuc::ContainerVisual const& to, const wstring& t, float px, int weight, uint32_t argb, float x, float y, int align, float maxW, const wchar_t* font) {
    auto b = MakeText(t.empty() ? L" " : t, px * k_, weight, argb, (int)(maxW * k_), font ? font : L"Microsoft YaHei UI");
    float w = (float)b.w, h = (float)b.h, left = x * k_ - (align == 1 ? w / 2 : align == 2 ? w : 0.f);
    int pad = 0;
    uint32_t rgb = argb & 0xFFFFFF;
    if (rgb == 0xFFFFFF && !look_.solid) { pad = std::max(3, (int)std::round(std::clamp(px * .28f, 4.f, 14.f) * k_)); b = MakeHalo(b, pad, px > 40 ? .30f : .5f); }     // 白字下面一点淡影子；黑字什么都不垫
    auto v = Put(to, b, std::round(left) - pad, std::round(y * k_ - h / 2) - pad);
    textW_ = w;
    return v;
}
void Desk::Plate(Card& c, int id, float x, float y, float w, float h, float r) {      // 可以点的一块区域，鼠标放上去会亮
    Zone z{ c.uid, id, { (LONG)P(x), (LONG)P(y), (LONG)P(x + w), (LONG)P(y + h) } };
    z.hot = Put(c.body, MakeRound((int)P(w), (int)P(h), r * k_, day_ ? 0x1C14171C : 0x2EFFFFFF), P(x), P(y));
    z.hot.Opacity(0);
    zones_.push_back(z);
}
void Desk::Icon(Card& c, int id, const wchar_t* glyph, float cx, float cy, float size, float box, uint32_t color) {
    Plate(c, id, cx - box / 2, cy - box / 2, box, box, box / 2);
    auto b = DrawGlyph(glyph[0], (int)P(size), color);
    if (b.px.empty()) b = MakeText(glyph, size * k_, FW_NORMAL, color, 300, kIcons);
    Put(c.body, b, cx * k_ - b.w / 2.f, cy * k_ - b.h / 2.f);
}
void Desk::Bar(wuc::ContainerVisual const& to, float x, float y, float w, float h, uint32_t col, wuc::SpriteVisual* fill) {
    auto& c = g_gfx.comp;
    auto v = c.CreateContainerVisual();
    float pw = P(w), ph = std::max(2.f, P(h));
    v.Offset({ P(x), P(y - h / 2), 0 });
    v.Size({ pw, ph });
    auto k = c.CreateRectangleClip(0, 0, pw, ph);
    float2 r{ ph / 2, ph / 2 };
    k.TopLeftRadius(r); k.TopRightRadius(r); k.BottomLeftRadius(r); k.BottomRightRadius(r);
    v.Clip(k);
    auto a = c.CreateSpriteVisual(), b = c.CreateSpriteVisual();
    a.Size({ pw, ph }); a.Brush(c.CreateColorBrush(Col(day_ ? 0x2814171C : 0x4AFFFFFF)));
    b.Size({ 0, ph }); b.Brush(c.CreateColorBrush(Col(col)));
    v.Children().InsertAtTop(a); v.Children().InsertAtTop(b);
    to.Children().InsertAtTop(v);
    *fill = b;
}
wuc::CompositionEllipseGeometry Desk::Ring(Card& c, float cx, float cy, float r, float thick, uint32_t col) {
    auto& cp = g_gfx.comp;
    auto sv = cp.CreateShapeVisual();
    sv.Size({ c.w, c.h });
    wuc::CompositionEllipseGeometry last{ nullptr };
    for (int i = 0; i < 2; i++) {
        auto g = cp.CreateEllipseGeometry();
        g.Center({ cx * k_, cy * k_ }); g.Radius({ r * k_, r * k_ });
        auto s = cp.CreateSpriteShape(g);
        s.StrokeThickness(std::max(2.f, thick * k_));
        s.StrokeStartCap(wuc::CompositionStrokeCap::Round); s.StrokeEndCap(wuc::CompositionStrokeCap::Round);
        s.StrokeBrush(cp.CreateColorBrush(Col(i ? col : day_ ? 0x2414171C : 0x38FFFFFF)));
        s.CenterPoint({ cx * k_, cy * k_ }); s.RotationAngleInDegrees(-90);
        sv.Shapes().Append(s);
        last = g;
    }
    c.body.Children().InsertAtTop(sv);
    return last;
}

// ---- 时间：四种样子；小号是一只指针表 ----
static bool HasFont(const wchar_t* f) {
    HDC dc = GetDC(nullptr);
    int n = EnumFontFamiliesW(dc, f, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM) { return 0; }, 0);
    ReleaseDC(nullptr, dc);
    return n == 0;
}
static wstring Hanzi(int n) {
    static const wchar_t* d[] = { L"零", L"一", L"二", L"三", L"四", L"五", L"六", L"七", L"八", L"九" };
    if (n < 10) return d[n];
    return (n >= 20 ? wstring(d[n / 10]) : L"") + L"十" + (n % 10 ? d[n % 10] : L"");
}
void Desk::FillClock(Card& c) {
    SYSTEMTIME t; GetLocalTime(&t);
    static const wchar_t* wk[] = { L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday" };
    static const wchar_t* cn[] = { L"星期日", L"星期一", L"星期二", L"星期三", L"星期四", L"星期五", L"星期六" };
    auto lunar = logic::LunarText(logic::Lunar(t.wYear, t.wMonth, t.wDay));
    if (c.gw <= c.gh) {
        auto hand = [&](float w, float len, float tail, float deg, uint32_t col) {
            auto v = Put(c.body, MakeRound(std::max(2, (int)P(w)), (int)P(len + tail), w * k_ / 2, col), 0, 0);
            v.Offset({ P(kS / 2) - v.Size().x / 2, P(kS / 2) - P(len), 0 });
            v.CenterPoint({ v.Size().x / 2, P(len), 0 });
            v.RotationAngleInDegrees(deg);
        };
        for (int i = 0; i < 60; i++) {
            bool big = i % 5 == 0;
            auto v = Put(c.body, MakeRound(std::max(1, (int)P(big ? 3.2f : 1.6f)), (int)P(big ? 11.f : 6.f), 1.6f * k_, Ink(big ? 235 : 110)), 0, 0);
            v.Offset({ P(kS / 2) - v.Size().x / 2, P(17), 0 });
            v.CenterPoint({ v.Size().x / 2, P(kS / 2) - P(17), 0 });
            v.RotationAngleInDegrees(i * 6.f);
        }
        Text(c.body, std::to_wstring(t.wDay), 17, FW_SEMIBOLD, AccentInk(), kS / 2, 130, 1, 60, kNum);
        hand(7, 42, 0, (t.wHour % 12 + t.wMinute / 60.f) * 30, Ink());
        hand(5, 64, 0, t.wMinute * 6.f, Ink());
        Put(c.body, MakeRound((int)P(13), (int)P(13), P(13) / 2, Accent()), P(kS / 2) - P(6.5f), P(kS / 2) - P(6.5f));
        return;
    }
    wchar_t b[32]; swprintf_s(b, L"%d:%02d", t.wHour, t.wMinute);
    wchar_t d[32]; swprintf_s(d, L"%d月%d日", t.wMonth, t.wDay);
    switch (g_cfg.style.clock) {
    case 1:                                                  // 大粗体
        Text(c.body, b, 112, FW_BOLD, Ink(), kM / 2, 82, 1, 390, kNum);
        Text(c.body, wstring(d) + L"  " + cn[t.wDayOfWeek] + L"  " + lunar, 15.5f, FW_MEDIUM, Ink(225), kM / 2, 157, 1);
        break;
    case 2: {                                                // 衬线
        static const wchar_t* f = HasFont(L"Bodoni MT") ? L"Bodoni MT" : L"Georgia";
        wstring w = wk[t.wDayOfWeek], sp;
        for (auto ch : w) { sp += (wchar_t)towupper(ch); sp += L"  "; }
        Text(c.body, sp, 13.5f, FW_NORMAL, Ink(215), kM / 2 + 4, 38, 1, 390, f);
        Text(c.body, b, 92, FW_NORMAL, Ink(), kM / 2, 96, 1, 390, f);
        Text(c.body, wstring(d) + L"　" + lunar, 14.5f, FW_NORMAL, Ink(215), kM / 2, 158, 1);
        break;
    }
    case 3: {                                                // 汉字
        static const wchar_t* f = HasFont(L"华文中宋") ? L"华文中宋" : L"楷体";
        wstring h = Hanzi(t.wHour) + L"点", m = t.wMinute ? (t.wMinute < 10 ? L"零" : L"") + Hanzi(t.wMinute) + L"分" : L"整";
        float px = 48;
        Text(c.body, h, px, FW_NORMAL, Ink(), 28, 62, 0, 360, f);
        Text(c.body, m, px, FW_NORMAL, Ink(), 28, 122, 0, 360, f);
        Text(c.body, cn[t.wDayOfWeek], 15.5f, FW_MEDIUM, AccentInk(), kM - 28, 112, 2);
        Text(c.body, wstring(d) + L" " + lunar, 14.5f, FW_NORMAL, Ink(215), kM - 28, 138, 2);
        break;
    }
    default: {                                               // 细数字叠在一笔手写的星期上
        static const wchar_t* hand = HasFont(L"Vladimir Script") ? L"Vladimir Script" : L"Segoe Script";
        wstring day = L" " + wstring(wk[t.wDayOfWeek]) + L" ";
        for (float px = 122;; px *= .94f) { auto m = MakeText(day, px * k_, FW_NORMAL, Ink(day_ ? 40 : 70), 4000, hand); if (m.w <= P(384)) { Put(c.body, m, (c.w - m.w) / 2, P(88) - m.h / 2.f); break; } }
        Text(c.body, b, 70, FW_LIGHT, Ink(), kM / 2, 86, 1, 390, L"Segoe UI Variable Display Semil");
        Text(c.body, wstring(d) + L"　" + lunar, 16, FW_NORMAL, Ink(225), kM / 2, 150, 1);
    }
    }
}

// ---- 日历 ----
static const wchar_t* kWeek[] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
void Desk::FillCalendar(Card& c) {
    SYSTEMTIME t; GetLocalTime(&t);
    auto lunar = logic::LunarText(logic::Lunar(t.wYear, t.wMonth, t.wDay));
    if (c.gw <= c.gh) {
        Text(c.body, wstring(kWeek[t.wDayOfWeek]) + L" · " + std::to_wstring(t.wMonth) + L"月", 15, FW_SEMIBOLD, AccentInk(), kS / 2, 36, 1);
        Text(c.body, std::to_wstring(t.wDay), 88, FW_SEMIBOLD, Ink(), kS / 2, 94, 1, 180, kNum);
        Text(c.body, lunar, 14.5f, FW_MEDIUM, Ink(215), kS / 2, 155, 1);
        return;
    }
    int m0 = t.wYear * 12 + t.wMonth - 1 + calShift_, y = m0 / 12, m = m0 % 12 + 1;
    Icon(c, 1, L"\xE76B", 28, 32, 11, 28, Ink(200));
    Text(c.body, std::to_wstring(y) + L"年" + std::to_wstring(m) + L"月", 15, FW_SEMIBOLD, Ink(), 43, 32);
    Icon(c, 2, L"\xE76C", 43 + textW_ / k_ + 14, 32, 11, 28, Ink(200));
    Plate(c, 3, 18, 56, 118, 116, 18);                       // 今天。点一下回到本月
    Text(c.body, std::to_wstring(t.wDay), 58, FW_SEMIBOLD, Ink(), 77, 94, 1, 140, kNum);
    Text(c.body, lunar, 13.5f, FW_MEDIUM, Ink(), 77, 137, 1);
    int left = logic::DayNumber(t.wYear + 1, 1, 1) - logic::DayNumber(t.wYear, t.wMonth, t.wDay);
    Text(c.body, wstring(kWeek[t.wDayOfWeek]) + L" · 今年还剩" + std::to_wstring(left) + L"天", 11, FW_NORMAL, Ink(178), 77, 158, 1);
    const float x0 = 184, dx = 31.4f, y0 = 28;
    static const wchar_t* wd[] = { L"日", L"一", L"二", L"三", L"四", L"五", L"六" };
    for (int i = 0; i < 7; i++) Text(c.body, wd[i], 12, FW_NORMAL, Ink(178), x0 + i * dx, y0, 1);
    int off = logic::Weekday(y, m, 1), n = logic::MonthDays(y, m);
    float step = off + n > 35 ? 22.6f : 27.f;
    for (int d = 1; d <= n; d++) {
        int i = off + d - 1;
        float x = x0 + i % 7 * dx, yy = y0 + 27 + i / 7 * step;
        bool today = calShift_ == 0 && d == t.wDay;
        if (today) Put(c.body, MakeRound((int)P(25), (int)P(25), P(25) / 2, Accent()), P(x) - P(12.5f), P(yy) - P(12.5f));
        Text(c.body, std::to_wstring(d), 13.5f, FW_SEMIBOLD, today ? 0xFFFFFFFE : i % 7 == 0 || i % 7 == 6 ? Ink(165) : Ink(), x, yy, 1, 60, kNum);
    }
}

// ---- 音乐 ----
static wstring Mmss(double s) { wchar_t b[16]; int v = (int)std::max(0., s); swprintf_s(b, L"%d:%02d", v / 60, v % 60); return b; }
void Desk::FillMusic(Card& c) {
    tNow_ = tLeft_ = nullptr; seek_ = {}; sNow_.clear(); sLeft_.clear();
    const wchar_t* pp = media_.playing ? L"\xF8AE" : L"\xF5B0";
    if (c.gw <= c.gh) {                                       // 小号：整张都是封面
        Bitmap32 art = media_.has ? RoundPicture(media_.art, (int)c.w, P((float)g_cfg.style.radius) / c.zoom) : Bitmap32{};
        bool pic = !art.px.empty();
        if (pic) {
            for (int y = 0; y < art.h; y++) {                // 下半截压暗，字才看得清
                uint32_t k = (uint32_t)(255 * (1 - .72f * std::pow(std::clamp((y / (float)art.h - .35f) / .65f, 0.f, 1.f), 1.2f)));
                for (int x = 0; x < art.w; x++) { auto& p = art.px[(size_t)y * art.w + x]; uint32_t q = p & 0xFF000000; for (int s = 0; s < 24; s += 8) q |= (((p >> s) & 255) * k / 255) << s; p = q; }
            }
            Put(c.body, art, 0, 0);
        } else { auto n = DrawGlyph(0xEC4F, (int)P(46), Ink(170)); Put(c.body, n, (c.w - n.w) / 2, P(62) - n.h / 2.f); }
        uint32_t ink = pic ? 0xFFFFFFFF : Ink();
        Text(c.body, media_.has ? media_.title : L"还没有放歌", 15, FW_SEMIBOLD, ink, 18, media_.artist.empty() ? 162.f : 146.f, 0, media_.has ? 112.f : 160.f);
        if (media_.has && !media_.artist.empty()) Text(c.body, media_.artist, 12, FW_NORMAL, (ink & 0xFFFFFF) | 0xD0000000, 18, 168, 0, 112);
        if (media_.has) Icon(c, 2, pp, kS - 32, 157, 21, 44, ink);
        return;
    }
    float a = 62;
    Bitmap32 art = media_.has ? RoundPicture(media_.art, (int)P(a), 13 * k_) : Bitmap32{};
    if (art.px.empty()) {
        art = MakeRound((int)P(a), (int)P(a), 13 * k_, day_ ? 0x1E14171C : 0x2EFFFFFF);
        auto n = DrawGlyph(0xEC4F, (int)P(26), Ink(200));
        Blit(art, n, (art.w - n.w) / 2, (art.h - n.h) / 2);
    }
    Put(c.body, art, P(kPadX - 2), P(20));
    float tx = kPadX + a + 14, mw = kM - tx - kPadX;
    if (!media_.has) {
        Text(c.body, L"还没有放歌", 17, FW_SEMIBOLD, Ink(), tx, 40);
        Text(c.body, L"打开网易云或 QQ 音乐就会显示", 13, FW_NORMAL, Ink(178), tx, 64);
    } else {
        bool who = !media_.artist.empty();
        Text(c.body, media_.title, 17, FW_SEMIBOLD, Ink(), tx, who ? 39.f : 51.f, 0, mw);
        if (who) Text(c.body, media_.artist, 13.5f, FW_NORMAL, Ink(210), tx, 64, 0, mw);
    }
    if (media_.has && media_.len > 1) {
        double now = std::clamp(media_.pos + (media_.playing ? (GetTickCount64() - media_.at) / 1000. : 0.), 0., media_.len);
        wuc::SpriteVisual run{ nullptr };
        float x = 74, w = kM - 2 * x;
        Bar(c.body, x, 104, w, 5, Ink(240), &run);
        float full = P(w), h = run.Size().y;
        run.Size({ (float)(full * now / media_.len), h });
        if (media_.playing && media_.len - now > .5) {        // 系统匀速推进，不用自己每帧刷新
            auto an = g_gfx.comp.CreateScalarKeyFrameAnimation();
            an.InsertKeyFrame(1, full, g_gfx.comp.CreateLinearEasingFunction());
            an.Duration(Ms((int)((media_.len - now) * 1000)));
            run.StartAnimation(L"Size.X", an);
        }
        seek_ = { (LONG)P(x), (LONG)P(93), (LONG)P(x + w), (LONG)P(115) };
        zones_.push_back({ c.uid, 4, seek_ });
        Seconds();
    }
    uint32_t ink = media_.has ? Ink() : Ink(90);
    Icon(c, 1, L"\xF8AC", kM / 2 - 92, 151, 26, 48, ink);
    Icon(c, 2, pp, kM / 2, 151, 27, 52, ink);
    Icon(c, 3, L"\xF8AD", kM / 2 + 92, 151, 26, 48, ink);
}

// ---- 每秒一次的小字：歌曲时间、专注倒计时。看不见的时候不跑 ----
void Desk::Seconds() {
    auto swap = [&](int uid, wuc::SpriteVisual& v, wstring& old, const wstring& s, auto&& make) {
        auto* c = At(uid);
        if (!c || (s == old && v)) return;
        if (v && v.Parent()) v.Parent().Children().Remove(v);
        old = s;
        const float k = k_;
        As as(*this, *c);
        k_ *= c->zoom; v = make(*c); k_ = k;
    };
    if (auto* m = At(Music); m && m->gw > m->gh && media_.has && media_.len > 1) {
        double now = std::clamp(media_.pos + (media_.playing ? (GetTickCount64() - media_.at) / 1000. : 0.), 0., media_.len);
        wstring a = Mmss(now), b = L"-" + Mmss(media_.len - now);
        swap(Music, tNow_, sNow_, a, [&](Card& c) { return Text(c.body, a, 12.5f, FW_NORMAL, Ink(210), 24, 104, 0, 60, kNum); });
        swap(Music, tLeft_, sLeft_, b, [&](Card& c) { return Text(c.body, b, 12.5f, FW_NORMAL, Ink(210), kM - 24, 104, 2, 60, kNum); });
    }
    if (focus_.Running()) {
        wstring s = Mmss(std::ceil(focus_.Left(GetTickCount64()) / 1000.));
        swap(Focus, focusText_, sFocus_, s, [&](Card& c) { return Text(c.body, s, 34, FW_SEMIBOLD, Ink(), kS / 2, 92, 1, 180, kNum); });
    }
}

// ---- 电脑状态 ----
static const float kPx[4] = { kPadX, 212, kPadX, 212 }, kPy[4] = { 66, 66, 128, 128 };
static const uint32_t kPerf[4] = { 0xFF4FA3FF, 0xFFFF7E72, 0xFF4CCB86, 0xFFF2B53C };
void Desk::FillPerf(Card& c) {
    for (auto& v : perfText_) v = nullptr;
    for (auto& v : perfFill_) v = nullptr;
    for (auto& v : perfRing_) v = nullptr;
    for (auto& s : perfOld_) s.clear();
    if (c.gw <= c.gh) {
        const wchar_t* n[] = { L"处理器", L"显卡", L"内存", L"电量" };
        for (int i = 0; i < 4; i++) {
            float x = i % 2 ? 139.f : 53.f, y = i / 2 ? 139.f : 53.f;
            perfRing_[i] = Ring(c, x, y, 32, 6, kPerf[i]);
            Text(c.body, n[i], 10.5f, FW_NORMAL, Ink(200), x, y + 12, 1, 60);
        }
        PerfUpdate(true);
        return;
    }
    Text(c.body, L"电脑状态", 15, FW_SEMIBOLD, Ink(), kPadX, 30);
    const wchar_t* n[] = { L"处理器", L"显卡", L"内存", L"网速" };
    for (int i = 0; i < 4; i++) {
        Text(c.body, n[i], 13, FW_NORMAL, Ink(210), kPx[i], kPy[i]);
        if (i < 3) Bar(c.body, kPx[i], kPy[i] + 20, 164, 5, kPerf[i], &perfFill_[i]);
    }
    PerfUpdate(true);
}
static wstring Speed(double b) {
    wchar_t t[32];
    if (b < 1024 * 1000) swprintf_s(t, L"%.0f KB/s", b / 1024); else swprintf_s(t, L"%.1f MB/s", b / 1048576);
    return t;
}
void Desk::PerfUpdate(bool first) {
    auto* c = At(Perf);
    if (!c) return;
    if (!first || !perf_.memAll) perf_ = ReadPerf();
    auto& p = perf_;
    struct Back { float& k; float v; ~Back() { k = v; } } back{ k_, k_ };
    As as(*this, *c);
    if (!first) k_ *= c->zoom;                               // 第一次是在 Fill 里调用的，已经放大过了
    auto put = [&](int slot, const wstring& s, float px, int w, uint32_t ink, float x, float y, int al, const wchar_t* font) {
        auto& v = perfText_[slot];
        if (s == perfOld_[slot] && v) return;
        if (v && v.Parent()) v.Parent().Children().Remove(v);
        perfOld_[slot] = s;
        v = Text(c->body, s, px, w, ink, x, y, al, 170, font);
    };
    auto run = [&](wuc::CompositionObject const& o, const wchar_t* prop, float to) {
        auto a = g_gfx.comp.CreateScalarKeyFrameAnimation();
        a.InsertKeyFrame(1, to, ease_);
        a.Duration(Ms(look_.animate ? 700 : 1));
        o.StartAnimation(prop, a);
    };
    float val[4] = { p.cpu, p.gpu, p.mem, p.battery >= 0 ? p.battery / 100.f : 1.f };
    if (c->gw <= c->gh) {
        for (int i = 0; i < 4; i++) {
            put(i, i == 3 && p.battery < 0 ? L"电源" : std::to_wstring((int)(val[i] * 100 + .5f)), i == 3 && p.battery < 0 ? 13.f : 19.f, FW_SEMIBOLD, Ink(), i % 2 ? 139.f : 53.f, i / 2 ? 134.f : 48.f, 1, kNum);
            if (perfRing_[i]) run(perfRing_[i], L"TrimEnd", std::max(.002f, val[i]));
        }
        return;
    }
    for (int i = 0; i < 3; i++) {
        put(i, std::to_wstring((int)(val[i] * 100 + .5f)) + L"%", 19, FW_SEMIBOLD, Ink(), kPx[i] + 164, kPy[i] - 1, 2, kNum);
        if (perfFill_[i]) run(perfFill_[i], L"Size.X", std::max(P(3), P(164) * val[i]));
    }
    wchar_t b[64];
    swprintf_s(b, L"已用 %.1f / %.0f GB", p.memUsed, p.memAll);
    put(4, b, 11.5f, FW_NORMAL, Ink(178), kPadX, 167, 0, nullptr);
    put(3, L"↓ " + Speed(p.down), 13.5f, FW_SEMIBOLD, Ink(), 376, 128, 2, nullptr);
    put(5, L"↑ " + Speed(p.up), 12, FW_NORMAL, Ink(178), 376, 152, 2, nullptr);
    if (p.battery >= 0) put(6, (p.charging ? L"接着电源 " : L"电池 ") + std::to_wstring(p.battery) + L"%", 12.5f, FW_NORMAL, !p.charging && p.battery <= 20 ? 0xFFE9524A : Ink(178), 376, 30, 2, nullptr);
}

// ---- 待办 ----
static Bitmap32 Hollow(int n, int in, uint32_t argb) {          // 空心圆圈
    auto r = MakeRound(n, n, n / 2.f, argb), k = MakeRound(in, in, in / 2.f, 0xFF000000);
    int o = (n - in) / 2;
    for (int y = 0; y < in; y++) for (int x = 0; x < in; x++) {
        auto& q = r.px[(size_t)(y + o) * n + x + o];
        uint32_t keep = 255 - (k.px[(size_t)y * in + x] >> 24), z = 0;
        for (int s = 0; s < 32; s += 8) z |= (((q >> s) & 255) * keep / 255) << s;
        q = z;
    }
    return r;
}
void Desk::FillTodo(Card& c) {
    auto& v = g_cfg.todo;
    int done = (int)std::count_if(v.begin(), v.end(), [](auto& t) { return t.first; }), n = (int)v.size(), room = std::max(1, (int)((c.h / k_ - 50) / 33));
    const float w = c.w / k_;
    Text(c.body, L"今日待办", 15, FW_SEMIBOLD, Ink(), kPadX, 30);
    if (n) Text(c.body, std::to_wstring(done) + L" / " + std::to_wstring(n), 12.5f, FW_NORMAL, Ink(178), w - 58, 30, 2, 80, kNum);
    Icon(c, 1, L"\xE710", w - 32, 30, 14, 32, Ink());
    if (!n) {
        Text(c.body, L"点右上角的 ＋ 写一件今天要做的事", 13.5f, FW_NORMAL, Ink(178), kPadX, 74, 0, w - 2 * kPadX);
        Text(c.body, L"做完点一下打勾，右键可以删掉", 13.5f, FW_NORMAL, Ink(178), kPadX, 100, 0, w - 2 * kPadX);
        return;
    }
    todoTop_ = std::clamp(todoTop_, 0, std::max(0, n - room));
    int D = 2 * (int)std::round(P(19) / 2);
    for (int i = 0; i < room && todoTop_ + i < n; i++) {
        auto& t = v[todoTop_ + i];
        float y = 66 + i * 33.f;
        Plate(c, 100 + todoTop_ + i, 14, y - 16, w - 28, 32, 12);
        Bitmap32 r = t.first ? MakeRound(D, D, D / 2.f, Accent()) : Hollow(D, D - 2 * std::max(1, (int)std::round(1.5f * k_)), Ink(180));
        if (t.first) { auto g = MakeText(L"\xE73E", 11 * k_, FW_BOLD, 0xFFFFFFFF, 60, kIcons); Blit(r, g, (r.w - g.w) / 2, (r.h - g.h) / 2); }
        Put(c.body, r, P(kPadX), y * k_ - D / 2.f);
        Text(c.body, t.second, 14.5f, FW_NORMAL, t.first ? Ink(165) : Ink(), kPadX + 31, y, 0, w - 2 * kPadX - 40);
        if (t.first) {
            auto l = g_gfx.comp.CreateSpriteVisual();
            l.Size({ textW_, std::max(1.f, P(1.2f)) });
            l.Offset({ P(kPadX + 31), P(y + 1), 0 });
            l.Brush(g_gfx.comp.CreateColorBrush(Col(Ink(130))));
            c.body.Children().InsertAtTop(l);
        }
    }
}

// ---- 专注：一圈光慢慢走完 ----
void Desk::FillFocus(Card& c) {
    double all = g_cfg.focusMin * 60., left = focus_.Left(GetTickCount64()) / 1000.;
    auto g = Ring(c, kS / 2, kS / 2, 77, 6, Accent());
    g.TrimEnd((float)(left / all));
    if (focus_.Running()) {
        auto a = g_gfx.comp.CreateScalarKeyFrameAnimation();
        a.InsertKeyFrame(0, (float)(left / all)); a.InsertKeyFrame(1, 0, g_gfx.comp.CreateLinearEasingFunction());
        a.Duration(Ms(std::max(1, (int)(left * 1000))));
        g.StartAnimation(L"TrimEnd", a);
    }
    wstring caption = focus_.Running() ? L"专注中" : left < all ? L"暂停了" : L"专注";
    if (!focus_.title.empty() && focus_.Running()) caption = focus_.title;
    Text(c.body, caption, 13, FW_NORMAL, Ink(210), kS / 2, 62, 1, 112);
    sFocus_ = Mmss(std::ceil(left));
    focusText_ = Text(c.body, sFocus_, 34, FW_SEMIBOLD, Ink(), kS / 2, 92, 1, 180, kNum);
    float shift = focus_.Idle(g_cfg.focusMin) ? 0.f : 17.f;
    Icon(c, 1, focus_.Running() ? L"\xF8AE" : L"\xF5B0", kS / 2 - shift, 130, 15, 32, Ink());
    if (shift) Icon(c, 2, L"\xE72C", kS / 2 + shift, 130, 14, 32, Ink());
}

// ---- 倒数日 ----
struct DayTo { wstring name; int y, m, d; };
static DayTo Target(int which) {
    SYSTEMTIME t; GetLocalTime(&t);
    int now = logic::DayNumber(t.wYear, t.wMonth, t.wDay);
    auto next = [&](const wchar_t* n, int m, int d) { int y = t.wYear; if (logic::DayNumber(y, m, d) < now) y++; return DayTo{ n, y, m, d }; };
    if (which % 4 == 0) for (int y = t.wYear; y < t.wYear + 2; y++) {
        int i = y - logic::kLunarFrom;
        if (i >= 0 && i < (int)std::size(logic::kLunar) && logic::DayNumber(y, logic::kLunar[i].m, logic::kLunar[i].d) >= now) return { L"春节", y, logic::kLunar[i].m, logic::kLunar[i].d };
    }
    if (which % 4 == 2) return next(L"劳动节", 5, 1);
    if (which % 4 == 3) return next(L"国庆节", 10, 1);
    return next(L"元旦", 1, 1);
}
void Desk::FillCount(Card& c) {
    SYSTEMTIME t; GetLocalTime(&t);
    DayTo d = Target(g_cfg.countTo);
    int left = logic::DayNumber(d.y, d.m, d.d) - logic::DayNumber(t.wYear, t.wMonth, t.wDay);
    Plate(c, 1, 8, 8, kS - 16, kS - 16, 22);
    Text(c.body, left ? L"距离" + d.name + L"还有" : L"今天是", 14, FW_MEDIUM, AccentInk(), kS / 2, 38, 1);
    if (left) { Text(c.body, std::to_wstring(left), 78, FW_SEMIBOLD, Ink(), kS / 2, 95, 1, 180, kNum); }
    else Text(c.body, d.name, 40, FW_SEMIBOLD, Ink(), kS / 2, 96, 1);
    Text(c.body, std::to_wstring(d.m) + L"月" + std::to_wstring(d.d) + L"日 " + kWeek[logic::Weekday(d.y, d.m, d.d)], 12.5f, FW_NORMAL, Ink(190), kS / 2, 155, 1);
}
