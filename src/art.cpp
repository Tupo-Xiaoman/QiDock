// 自己画的图标：搜索、日历、终端、后台图标、废纸篓，以及 Windows 标志。
// 坐标统一用 0~100，按 4 倍大小画好再缩小，边缘才足够干净。只在启动时画一次。
#include "common.h"
#include <functional>
#include <objidl.h>
#include <propidl.h>
#include <shellapi.h>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
using namespace Gdiplus;

namespace {
struct Session {                                  // 画完就卸掉，不常驻内存
    ULONG_PTR t{};
    Session() { GdiplusStartupInput i; GdiplusStartup(&t, &i, nullptr); }
    ~Session() { GdiplusShutdown(t); }
};
Color C(uint32_t rgb, float a = 1) { return Color((BYTE)(a * 255 + .5f), (BYTE)(rgb >> 16), (BYTE)(rgb >> 8), (BYTE)rgb); }

struct Canvas {
    int n;
    Bitmap32 px;
    explicit Canvas(int size) : n(size), px{ size, size, vector<uint32_t>((size_t)size * size) } {}
    void Layer(const std::function<void(Graphics&)>& f, float shadow = 0, float blur = 3, float dy = 2, uint32_t tone = 0) {
        Bitmap32 l{ n, n, vector<uint32_t>((size_t)n * n) };
        {
            Bitmap b(n, n, n * 4, PixelFormat32bppPARGB, (BYTE*)l.px.data());
            Graphics g(&b);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
            g.ScaleTransform(n / 100.f, n / 100.f);
            f(g);
            g.Flush(FlushIntentionSync);
        }
        if (shadow > 0) Shadow(l, shadow, blur, dy, tone);
        Blit(px, l, 0, 0);
    }
    void Shadow(const Bitmap32& l, float k, float blur, float dy, uint32_t tone) {
        vector<float> a((size_t)n * n), t((size_t)n * n);
        for (size_t i = 0; i < a.size(); i++) a[i] = (l.px[i] >> 24) / 255.f;
        int r = std::max(1, (int)(blur * n / 100 / 2));
        for (int pass = 0; pass < 6; pass++) {    // 横竖各三遍方框模糊 ≈ 高斯
            bool hz = pass % 2 == 0;
            for (int j = 0; j < n; j++) {
                float sum = 0;
                auto I = [&](int i) { i = std::clamp(i, 0, n - 1); return hz ? (size_t)j * n + i : (size_t)i * n + j; };
                for (int i = -r; i <= r; i++) sum += a[I(i)];
                for (int i = 0; i < n; i++) { t[I(i)] = sum / (2 * r + 1); sum += a[I(i + r + 1)] - a[I(i - r)]; }
            }
            a.swap(t);
        }
        Bitmap32 s{ n, n, vector<uint32_t>((size_t)n * n) };
        int off = (int)(dy * n / 100);
        for (int y = off; y < n; y++) for (int x = 0; x < n; x++) {
            float v = a[(size_t)(y - off) * n + x] * k;
            uint32_t q = (uint32_t)(v * 255 + .5f) << 24;
            for (int i = 0; i < 24; i += 8) q |= (uint32_t)(((tone >> i) & 255) * v + .5f) << i;
            s.px[(size_t)y * n + x] = q;
        }
        Blit(px, s, 0, 0);
    }
    void Back(uint32_t top, uint32_t bottom) {
        Layer([&](Graphics& g) {
            LinearGradientBrush b(PointF(0, -1), PointF(0, 101), C(top), C(bottom));
            g.FillRectangle(&b, -1.f, -1.f, 102.f, 102.f);
        });
    }
};

void Round(GraphicsPath& p, float x, float y, float w, float h, float r) {
    p.AddArc(x, y, 2 * r, 2 * r, 180, 90);
    p.AddArc(x + w - 2 * r, y, 2 * r, 2 * r, 270, 90);
    p.AddArc(x + w - 2 * r, y + h - 2 * r, 2 * r, 2 * r, 0, 90);
    p.AddArc(x, y + h - 2 * r, 2 * r, 2 * r, 90, 90);
    p.CloseFigure();
}
void Fill(Graphics& g, GraphicsPath& p, float y0, float y1, Color a, Color b) {
    LinearGradientBrush br(PointF(0, y0 - 1), PointF(0, y1 + 1), a, b);
    br.SetWrapMode(WrapModeTileFlipXY);
    g.FillPath(&br, &p);
}

void Windows(Canvas& c) {                         // Windows 11 的四格标志
    c.Back(0xFFFFFF, 0xF6F6F8);
    c.Layer([](Graphics& g) {
        LinearGradientBrush b(PointF(20, 20), PointF(80, 80), C(0x5CD0FF), C(0x0067D8));
        b.SetWrapMode(WrapModeTileFlipXY);
        for (int i = 0; i < 4; i++) {
            GraphicsPath p;
            Round(p, i % 2 ? 51.5f : 22.f, i / 2 ? 51.5f : 22.f, 26.5f, 26.5f, 2.2f);
            g.FillPath(&b, &p);
        }
    });
}

void SearchIcon(Canvas& c) {
    c.Back(0x35BEFF, 0x0756D9);
    c.Layer([](Graphics& g) {
        SolidBrush lens(C(0xFFFFFF, .14f));
        g.FillEllipse(&lens, 21.f, 21.f, 45.f, 45.f);
        LinearGradientBrush b(PointF(0, 15), PointF(0, 84), C(0xFFFFFF), C(0xE7F6FF));
        Pen rim(&b, 8.f), handle(&b, 10.f);
        handle.SetEndCap(LineCapRound);
        g.DrawLine(&handle, 59.f, 59.f, 78.f, 78.f);
        g.DrawEllipse(&rim, 21.f, 21.f, 45.f, 45.f);
    }, .24f, 4, 1.5f, 0x063A94);
}

void Terminal(Canvas& c) {
    c.Back(0x5B8CFF, 0x2247C9);
    c.Layer([](Graphics& g) {
        LinearGradientBrush b(PointF(0, 26), PointF(0, 76), C(0xFFFFFF), C(0xDCE6FF));
        Pen p(&b, 9.5f);
        p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
        PointF v[3] = { { 27, 31 }, { 47, 49 }, { 27, 67 } };
        g.DrawLines(&p, v, 3);
        g.DrawLine(&p, 54.f, 69.f, 73.f, 69.f);
    }, .28f, 5, 1.6f, 0x0A1F70);
}

void Tray(Canvas& c) {                            // 后台图标：沿用大家认得的“向上箭头”
    c.Back(0xA5A8B0, 0x63666F);
    c.Layer([](Graphics& g) {
        LinearGradientBrush b(PointF(0, 30), PointF(0, 70), C(0xFFFFFF), C(0xE6E8EC));
        Pen p(&b, 10);
        p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
        PointF v[3] = { { 28, 60 }, { 50, 39 }, { 72, 60 } };
        g.DrawLines(&p, v, 3);
    }, .28f, 5, 1.6f, 0x1C1E24);
}

void Studio(Canvas& c) {                          // 桌面工作台：几块叠着的玻璃卡片
    c.Back(0x7C9BFF, 0x5A3FD6);
    c.Layer([](Graphics& g) {
        struct { float x, y, w, h; uint32_t a, b; float o; } q[] = { { 20, 22, 35, 24, 0xFFFFFF, 0xDDE4FF, .98f }, { 20, 52, 35, 27, 0xFFFFFF, 0xDDE4FF, .62f }, { 60, 22, 20, 57, 0xFFFFFF, 0xDDE4FF, .80f } };
        for (auto& e : q) { GraphicsPath p; Round(p, e.x, e.y, e.w, e.h, 6.5f); Fill(g, p, e.y, e.y + e.h, C(e.a, e.o), C(e.b, e.o)); }
    }, .26f, 5, 1.6f, 0x1B1259);
}

void Day(Canvas& c) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    const wchar_t* wk[] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    c.Back(0xFFFFFF, 0xF6F6F8);
    float n = (float)c.n;
    auto a = MakeText(wk[t.wDayOfWeek], n * .185f, FW_SEMIBOLD, 0xFFFF3B30, c.n);
    auto b = MakeText(std::to_wstring(t.wDay), n * .60f, FW_LIGHT, 0xFF1D1D1F, c.n, L"Segoe UI Variable Display");
    auto ink = [](const Bitmap32& m) {            // 按笔画的真实位置居中，不受字体留白影响
        RECT r{ m.w, m.h, 0, 0 };
        for (int y = 0; y < m.h; y++) for (int x = 0; x < m.w; x++) if (m.px[(size_t)y * m.w + x] >> 28) {
            r.left = std::min<LONG>(r.left, x); r.right = std::max<LONG>(r.right, x + 1);
            r.top = std::min<LONG>(r.top, y); r.bottom = std::max<LONG>(r.bottom, y + 1);
        }
        return r;
    };
    RECT ra = ink(a), rb = ink(b);
    Blit(c.px, a, (int)(n / 2 - (ra.left + ra.right) / 2.f), (int)(n * .215f - (ra.top + ra.bottom) / 2.f));
    Blit(c.px, b, (int)(n / 2 - (rb.left + rb.right) / 2.f), (int)(n * .595f - (rb.top + rb.bottom) / 2.f));
}

void Bin(Canvas& c, bool full) {
    auto body = [](GraphicsPath& p, float in) {
        p.AddLine(18.f + in, 17.f, 26.f + in * .8f, 85.f);
        p.AddBezier(26.f + in * .8f, 85.f, 27.f, 97.f - in, 73.f, 97.f - in, 74.f - in * .8f, 85.f);
        p.AddLine(74.f - in * .8f, 85.f, 82.f - in, 17.f);
        p.AddBezier(82.f - in, 17.f, 80.f, 25.f, 20.f, 25.f, 18.f + in, 17.f);
        p.CloseFigure();
    };
    c.Layer([](Graphics& g) {                     // 里面的后壁
        GraphicsPath p;
        p.AddEllipse(18.f, 9.f, 64.f, 15.f);
        Fill(g, p, 9, 24, C(0x9AA3AE, .92f), C(0xC4CBD3, .92f));
    }, .16f, 5, 2);
    if (full) c.Layer([](Graphics& g) {           // 露出来的纸团
        struct { float x, y, w, h; uint32_t a, b; } q[] = { { 27, 5, 23, 18, 0xFFFFFF, 0xDADFE5 }, { 47, 2, 25, 20, 0xFDFDFE, 0xCFD5DC }, { 38, 8, 22, 15, 0xFFFFFF, 0xE3E7EB } };
        for (auto& e : q) {
            GraphicsPath p;
            PointF v[7] = { { e.x, e.y + e.h * .55f }, { e.x + e.w * .22f, e.y + e.h * .1f }, { e.x + e.w * .55f, e.y }, { e.x + e.w * .92f, e.y + e.h * .22f },
                { e.x + e.w, e.y + e.h * .7f }, { e.x + e.w * .62f, e.y + e.h }, { e.x + e.w * .2f, e.y + e.h * .95f } };
            p.AddClosedCurve(v, 7, .35f);
            Fill(g, p, e.y, e.y + e.h, C(e.a), C(e.b));
        }
    }, .20f, 3, 1);
    c.Layer([&](Graphics& g) {                    // 半透明的桶身
        GraphicsPath p;
        body(p, 0);
        LinearGradientBrush b(PointF(17, 0), PointF(83, 0), C(0xFFFFFF, .9f), C(0xFFFFFF, .9f));
        Color cs[5] = { C(0xDDE2E8, .93f), C(0xFBFCFD, .90f), C(0xEEF1F4, .86f), C(0xF7F9FA, .88f), C(0xC9D0D8, .93f) };
        REAL ps[5] = { 0, .22f, .55f, .78f, 1 };
        b.SetInterpolationColors(cs, ps, 5);
        g.FillPath(&b, &p);
        for (int i = -2; i <= 2; i++) {           // 竖向的凹槽，越往两边越密
            float t = i * .36f, x0 = 50 + 30 * std::sin(t), x1 = 50 + 23.5f * std::sin(t);
            Pen d(C(0x8A94A0, .34f), 2.4f), l(C(0xFFFFFF, .75f), 1.2f);
            d.SetStartCap(LineCapRound); d.SetEndCap(LineCapRound); l.SetStartCap(LineCapRound); l.SetEndCap(LineCapRound);
            float dy = 5 * std::cos(t);
            g.DrawLine(&d, x0, 28.f + dy, x1, 80.f + dy);
            g.DrawLine(&l, x0 + 1.6f, 28.f + dy, x1 + 1.6f, 80.f + dy);
        }
    }, .22f, 5, 1.5f);
    c.Layer([](Graphics& g) {                     // 桶口的一圈
        Pen a(C(0xFFFFFF, .98f), 3.4f), b(C(0xA9B2BC, .5f), 1.f);
        g.DrawEllipse(&b, 18.f, 10.6f, 64.f, 15.f);
        g.DrawEllipse(&a, 18.f, 9.f, 64.f, 15.f);
    });
    if (full) c.Layer([](Graphics& g) {           // 纸团挡在桶口后沿前面
        Region r(RectF(0, 0, 100, 13));
        g.SetClip(&r);
        GraphicsPath p;
        PointF v[7] = { { 33, 13 }, { 36, 6 }, { 47, 3 }, { 60, 2 }, { 68, 7 }, { 69, 14 }, { 50, 18 } };
        p.AddClosedCurve(v, 7, .35f);
        Fill(g, p, 2, 16, C(0xFFFFFF), C(0xE4E8EC));
    });
}

bool Ends(const wstring& s, const wchar_t* t) { wstring e = t; return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; }
}

Bitmap32 DrawArt(const Item& it, int size) {
    void (*f)(Canvas&) = nullptr;
    wstring exe = logic::Lower(it.app.exe), id = logic::Lower(it.app.aumid);
    if (it.kind == Item::Start) f = Windows;
    else if (it.kind == Item::Search) f = SearchIcon;
    else if (it.kind == Item::Calendar) f = Day;
    else if (it.kind == Item::Studio) f = Studio;
    else if (it.kind == Item::Tray) f = Tray;
    else if (it.kind == Item::Trash) {
        SHQUERYRBINFO q{ sizeof q };
        f = SUCCEEDED(SHQueryRecycleBinW(nullptr, &q)) && q.i64NumItems > 0 ? [](Canvas& c) { Bin(c, true); } : [](Canvas& c) { Bin(c, false); };
    }
    else if (Ends(exe, L"\\powershell.exe") || Ends(exe, L"\\pwsh.exe") || Ends(exe, L"\\cmd.exe") || id.find(L"windowsterminal") != wstring::npos) f = Terminal;
    if (!f) return {};
    Session gdi;
    Canvas c(size * 4);
    f(c);
    return Resample(c.px, { 0, 0, c.n, c.n }, size, size);
}

// 按钮图形：全部实心、圆角，粗细统一。code 沿用系统图标字体的编号，画不了的由调用方退回字体。
Bitmap32 DrawGlyph(wchar_t code, int size, uint32_t argb) {
    Color ink(argb), none(0);
    auto tri = [&](Graphics& g, float x, float y, float w, float h) {      // 圆角三角形，w 为负时朝左
        SolidBrush b(ink);
        Pen p(ink, 9);
        p.SetLineJoin(LineJoinRound);
        float k = w > 0 ? 4.5f : -4.5f;
        PointF v[3] = { { x + k, y - h / 2 + 7 }, { x + w - 2 * k, y }, { x + k, y + h / 2 - 7 } };
        GraphicsPath q;
        q.AddPolygon(v, 3);
        g.FillPath(&b, &q);
        g.DrawPath(&p, &q);
    };
    auto pill = [&](Graphics& g, float x, float y, float w, float h, Color c) {
        GraphicsPath q;
        Round(q, x, y, w, h, std::min(w, h) / 2 - .01f);
        SolidBrush b(c);
        g.FillPath(&b, &q);
    };
    auto speaker = [&](Graphics& g, float x) {
        SolidBrush b(ink);
        Pen p(ink, 6);
        p.SetLineJoin(LineJoinRound);
        PointF v[6] = { { x + 3, 39 }, { x + 15, 39 }, { x + 32, 24 }, { x + 32, 76 }, { x + 15, 61 }, { x + 3, 61 } };
        GraphicsPath q;
        q.AddPolygon(v, 6);
        g.FillPath(&b, &q);
        g.DrawPath(&p, &q);
    };
    std::function<void(Graphics&)> f;
    switch (code) {
    case 0xF5B0: f = [&](Graphics& g) { tri(g, 20, 50, 70, 80); }; break;                                         // 播放
    case 0xF8AE: f = [&](Graphics& g) { SolidBrush b(ink); GraphicsPath q; Round(q, 20, 12, 22, 76, 6); Round(q, 58, 12, 22, 76, 6); g.FillPath(&b, &q); }; break;
    case 0xF8AC: f = [&](Graphics& g) { tri(g, 52, 50, -50, 62); tri(g, 98, 50, -50, 62); }; break;               // 上一首
    case 0xF8AD: f = [&](Graphics& g) { tri(g, 2, 50, 50, 62); tri(g, 48, 50, 50, 62); }; break;                  // 下一首
    case 0xE74F: f = [&](Graphics& g) { speaker(g, 6); Pen p(ink, 7); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); g.DrawLine(&p, 58.f, 38.f, 82.f, 62.f); g.DrawLine(&p, 82.f, 38.f, 58.f, 62.f); }; break;
    case 0xE993: case 0xE994: case 0xE995: f = [&](Graphics& g) {
        speaker(g, 6);
        Pen p(ink, 7);
        p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        for (int i = 0; i <= code - 0xE993; i++) { float r = 15 + 14.f * i; g.DrawArc(&p, 44 - r, 50 - r, 2 * r, 2 * r, -46, 92); }
    }; break;
    case 0xE713: f = [&](Graphics& g) {                                                                          // 快捷设置：两个拨动开关
        for (int i = 0; i < 2; i++) { float y = 11 + 42.f * i, x = i ? 11.f : 55.f; pill(g, 5, y, 90, 36, ink); g.SetCompositingMode(CompositingModeSourceCopy); SolidBrush b(none); g.FillEllipse(&b, x, y + 6, 24.f, 24.f); g.SetCompositingMode(CompositingModeSourceOver); }
    }; break;
    case 0xEA8F: f = [&](Graphics& g) {                                                                          // 通知：铃铛
        SolidBrush b(ink);
        GraphicsPath q;
        q.AddBezier(50.f, 10.f, 72.f, 10.f, 78.f, 26.f, 78.f, 42.f);
        q.AddBezier(78.f, 42.f, 78.f, 60.f, 82.f, 62.f, 88.f, 70.f);
        q.AddBezier(88.f, 70.f, 91.f, 75.f, 88.f, 78.f, 84.f, 78.f);
        q.AddLine(84.f, 78.f, 16.f, 78.f);
        q.AddBezier(16.f, 78.f, 12.f, 78.f, 9.f, 75.f, 12.f, 70.f);
        q.AddBezier(12.f, 70.f, 18.f, 62.f, 22.f, 60.f, 22.f, 42.f);
        q.AddBezier(22.f, 42.f, 22.f, 26.f, 28.f, 10.f, 50.f, 10.f);
        g.FillPath(&b, &q);
        g.FillPie(&b, 37.f, 71.f, 26.f, 26.f, 14.f, 152.f);
    }; break;
    case 0xE70E: f = [&](Graphics& g) { SolidBrush b(ink); for (int i = 0; i < 3; i++) g.FillEllipse(&b, 9 + 32.f * i, 41.f, 18.f, 18.f); }; break;   // 更多
    case 0xEC4F: f = [&](Graphics& g) {                                                                          // 音符
        SolidBrush b(ink);
        PointF v[4] = { { 36, 20 }, { 84, 9 }, { 84, 27 }, { 36, 38 } };
        g.FillPolygon(&b, v, 4);
        g.FillRectangle(&b, 36.f, 22.f, 7.f, 56.f);
        g.FillRectangle(&b, 77.f, 14.f, 7.f, 53.f);
        g.FillEllipse(&b, 15.f, 67.f, 28.f, 22.f);
        g.FillEllipse(&b, 56.f, 56.f, 28.f, 22.f);
    }; break;
    default: return {};
    }
    Session gdi;
    Canvas c(size * 4);
    c.Layer(f);
    return Resample(c.px, { 0, 0, c.n, c.n }, size, size);
}
