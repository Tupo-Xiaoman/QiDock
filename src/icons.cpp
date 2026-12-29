// 图标和装饰图的绘制。全部用 CPU 画一次，之后交给系统合成，平时不再重画。
#include "common.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>

static uint32_t Pm(float r, float g, float b, float a) {   // 0..1 的颜色 → 预乘像素
    auto q = [](float v) { return (uint32_t)(std::clamp(v, 0.f, 1.f) * 255 + .5f); };
    return q(a) << 24 | q(r * a) << 16 | q(g * a) << 8 | q(b * a);
}
static uint32_t Over(uint32_t s, uint32_t d) {
    uint32_t ia = 255 - (s >> 24), r = 0;
    for (int i = 0; i < 32; i += 8) r |= std::min(255u, ((s >> i) & 255) + (((d >> i) & 255) * ia + 127) / 255) << i;
    return r;
}
static uint32_t Mul(uint32_t s, float k) {
    uint32_t r = 0;
    for (int i = 0; i < 32; i += 8) r |= (uint32_t)(((s >> i) & 255) * k + .5f) << i;
    return r;
}

static Bitmap32 FromHBITMAP(HBITMAP hb) {
    Bitmap32 o;
    BITMAP bm{};
    if (!GetObjectW(hb, sizeof bm, &bm) || bm.bmWidth <= 0) return o;
    o.w = bm.bmWidth; o.h = abs(bm.bmHeight);
    o.px.resize((size_t)o.w * o.h);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), o.w, -o.h, 1, 32, BI_RGB };
    HDC dc = GetDC(nullptr);
    GetDIBits(dc, hb, 0, o.h, o.px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    bool anyA = false, straight = false;
    for (auto p : o.px) {
        uint32_t a = p >> 24;
        if (a) anyA = true;
        if (a && (((p >> 16) & 255) > a || ((p >> 8) & 255) > a || (p & 255) > a)) straight = true;
    }
    for (auto& p : o.px) {
        if (!anyA) p |= 0xFF000000;
        else if (straight) { uint32_t a = p & 0xFF000000; p = a | (Mul(p, (a >> 24) / 255.f) & 0xFFFFFF); }
    }
    return o;
}

// 系统会在本进程里一直记着某个路径的图标，软件更新换了图标也拿不到新的。
// 程序自带 256 像素的大图时，直接从文件里读；没有的话返回空，交给系统处理。
static Bitmap32 LoadExeIcon(const wstring& path) {
    if (!logic::Lower(path).ends_with(L".exe")) return {};
    HMODULE m = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) return {};
    bool large = false;
    EnumResourceNamesW(m, RT_GROUP_ICON, [](HMODULE h, LPCWSTR type, LPWSTR name, LONG_PTR lp) -> BOOL {
        HRSRC r = FindResourceW(h, name, type);
        HGLOBAL g = r ? LoadResource(h, r) : nullptr;
        auto b = g ? (const BYTE*)LockResource(g) : nullptr;
        DWORD n = r ? SizeofResource(h, r) : 0;
        // 头 6 字节，后面每张图 14 字节；宽高为 0 就是 256
        for (DWORD at = 6, k = b && n >= 6 ? b[4] | b[5] << 8 : 0; k && at + 14 <= n; k--, at += 14)
            if (!b[at] && !b[at + 1]) *(bool*)lp = true;
        return FALSE;                                             // 只看第一组，和系统显示的是同一个
    }, (LONG_PTR)&large);
    FreeLibrary(m);
    HICON ic = nullptr;
    if (!large || PrivateExtractIconsW(path.c_str(), 0, 256, 256, &ic, nullptr, 1, 0) != 1 || !ic) return {};
    ICONINFO ii{};
    Bitmap32 o;
    if (GetIconInfo(ic, &ii)) {
        if (ii.hbmColor) { o = FromHBITMAP(ii.hbmColor); DeleteObject(ii.hbmColor); }
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
    }
    DestroyIcon(ic);
    return o;
}

static Bitmap32 LoadShellIcon(const wstring& path, int want = 256) {
    winrt::com_ptr<IShellItemImageFactory> f;
    HBITMAP hb = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(f.put())))) return {};
    if (FAILED(f->GetImage({ want, want }, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hb))) return {};
    Bitmap32 b = FromHBITMAP(hb);
    DeleteObject(hb);
    return b;
}

// 三角滤波缩放：缩小时按面积平均，小图标也不会有锯齿。
Bitmap32 Resample(const Bitmap32& s, RECT src, int w, int h) {
    int sw = src.right - src.left, sh = src.bottom - src.top;
    vector<float> t((size_t)w * sh * 4);
    auto weights = [](int i, int dst, int n, auto&& fn) {
        float k = (float)n / dst, sup = std::max(1.f, k), c = (i + .5f) * k - .5f, sum = 0;
        int a = (int)std::ceil(c - sup), b = (int)std::floor(c + sup);
        for (int j = a; j <= b; j++) sum += std::max(0.f, 1 - std::abs(j - c) / sup);
        for (int j = a; j <= b; j++) {
            float v = std::max(0.f, 1 - std::abs(j - c) / sup) / sum;
            if (v > 0) fn(std::clamp(j, 0, n - 1), v);
        }
    };
    for (int x = 0; x < w; x++) weights(x, w, sw, [&](int j, float k) {
        for (int y = 0; y < sh; y++) {
            uint32_t p = s.px[(size_t)(y + src.top) * s.w + j + src.left];
            for (int c = 0; c < 4; c++) t[((size_t)y * w + x) * 4 + c] += ((p >> (c * 8)) & 255) * k;
        }
    });
    Bitmap32 o{ w, h, vector<uint32_t>((size_t)w * h) };
    vector<float> row(w * 4);
    for (int y = 0; y < h; y++) {
        std::fill(row.begin(), row.end(), 0.f);
        weights(y, h, sh, [&](int j, float k) { for (int i = 0; i < w * 4; i++) row[i] += t[(size_t)j * w * 4 + i] * k; });
        for (int x = 0; x < w; x++) {
            uint32_t p = 0;
            for (int c = 0; c < 4; c++) p |= (uint32_t)std::clamp(row[x * 4 + c] + .5f, 0.f, 255.f) << (c * 8);
            o.px[(size_t)y * w + x] = p;
        }
    }
    return o;
}

static float Cover(float d) { return std::clamp(.5f - d, 0.f, 1.f); }
// 连续圆角的方块：直边是真的直，拐角慢慢过渡，不是普通圆角。返回到边缘的距离，内部为负。
static float Tile(float x, float y, float half) {
    float r = half * .54f, qx = std::abs(x) - half + r, qy = std::abs(y) - half + r;
    if (qx <= 0 || qy <= 0) return std::max(qx, qy) - r;
    return std::pow(std::pow(qx, 2.5f) + std::pow(qy, 2.5f), .4f) - r;
}

struct Rgb { float r, g, b; };
static Rgb Of(uint32_t p) { float a = std::max(1.f, (float)(p >> 24)); return { ((p >> 16) & 255) / a, ((p >> 8) & 255) / a, (p & 255) / a }; }
static float Lum(Rgb c) { return .2126f * c.r + .7152f * c.g + .0722f * c.b; }

// 把别的软件的图标变成满幅的图面：
//   本来是方块的，把底色铺满；本来是单色圆盘的，把底色扩成方块；其余的放在干净的底上。
static Bitmap32 Adapt(const Bitmap32& src, int S) {
    Bitmap32 o{ S, S, vector<uint32_t>((size_t)S * S) };
    RECT b{ src.w, src.h, 0, 0 };
    size_t solid = 0;
    float lum = 0, wsum = 0;
    auto at = [&](int x, int y) { return src.px[(size_t)y * src.w + x]; };
    for (int y = 0; y < src.h; y++) for (int x = 0; x < src.w; x++) {
        uint32_t p = at(x, y), a = p >> 24;
        if (a > 24) {
            b.left = std::min<LONG>(b.left, x); b.right = std::max<LONG>(b.right, x + 1);
            b.top = std::min<LONG>(b.top, y); b.bottom = std::max<LONG>(b.bottom, y + 1);
        }
        if (a > 200) { solid++; lum += Lum(Of(p)); wsum++; }
    }
    if (b.right <= b.left) return o;
    int w = b.right - b.left, h = b.bottom - b.top;
    float cov = (float)solid / ((float)w * h), asp = (float)w / h;
    bool boxy = asp > .92f && asp < 1.08f;
    // 沿轮廓往里走一点取色，看底色是不是同一种
    vector<Rgb> rim;
    for (int i = 0; i < 48; i++) {
        float t = i * 6.2831853f / 48, cx = b.left + w / 2.f, cy = b.top + h / 2.f;
        for (float k = .72f; k > .3f; k -= .01f) {
            int x = (int)(cx + std::cos(t) * w * k), y = (int)(cy + std::sin(t) * h * k);
            if (x < b.left || y < b.top || x >= b.right || y >= b.bottom || (at(x, y) >> 24) < 250) continue;
            x = (int)(cx + std::cos(t) * w * (k - .025f)); y = (int)(cy + std::sin(t) * h * (k - .025f));
            rim.push_back(Of(at(x, y)));
            break;
        }
    }
    Rgb top{}, bot{}, mean{};
    float dev = 1;
    if (rim.size() > 40) {
        int nt = 0, nb = 0;
        for (size_t i = 0; i < rim.size(); i++) {
            auto& c = rim[i];
            mean.r += c.r / rim.size(); mean.g += c.g / rim.size(); mean.b += c.b / rim.size();
            auto& d = i > rim.size() / 2 ? top : bot;          // 角度后半圈在上面
            (i > rim.size() / 2 ? nt : nb)++;
            d.r += c.r; d.g += c.g; d.b += c.b;
        }
        for (auto [d, n] : { std::pair{ &top, nt }, { &bot, nb } }) { d->r /= n; d->g /= n; d->b /= n; }
        dev = 0;
        for (auto& c : rim) dev += (std::abs(c.r - mean.r) + std::abs(c.g - mean.g) + std::abs(c.b - mean.b)) / rim.size();
    }
    bool full = boxy && cov > .88f, disc = boxy && !full && cov > .74f && dev < .22f;
    Rgb a0, a1;
    float k;
    if (full || disc) { a0 = top; a1 = bot; k = 1.f; if (full && dev > .5f) a0 = a1 = mean; }
    else if (wsum && lum / wsum > .86f) { a0 = { .24f, .24f, .26f }; a1 = { .10f, .10f, .11f }; k = .72f; }   // 浅色图形配深底
    else { a0 = { 1, 1, 1 }; a1 = { .965f, .965f, .97f }; k = cov > .6f && boxy ? .80f : .74f; }
    float f = S * k / std::max(w, h);
    int dw = full ? S : std::max(1, (int)(w * f + .5f)), dh = full ? S : std::max(1, (int)(h * f + .5f));
    Bitmap32 art = Resample(src, b, dw, dh);
    for (int y = 0; y < S; y++) {
        float v = (y + .5f) / S;
        for (int x = 0; x < S; x++) o.px[(size_t)y * S + x] = Pm(a0.r + (a1.r - a0.r) * v, a0.g + (a1.g - a0.g) * v, a0.b + (a1.b - a0.b) * v, 1);
    }
    if (disc) {                                                  // 圆盘的边缘融进底色，只留中间的图形
        for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) {
            float d = std::hypot(x + .5f - dw / 2.f, y + .5f - dh / 2.f) / (dw / 2.f);
            art.px[(size_t)y * dw + x] = Mul(art.px[(size_t)y * dw + x], std::clamp((.95f - d) / .06f, 0.f, 1.f));
        }
    }
    Blit(o, art, (S - dw) / 2, (S - dh) / 2);
    return o;
}

// 每个图标四周留 10% 给阴影，所以画布 = 1.2 × 图标。
Bitmap32 MakeIcon(const Item& it, int S) {
    int m = (int)std::ceil(S * .1f), P = S + 2 * m;
    bool bin = it.kind == Item::Trash;
    Bitmap32 art = DrawArt(it, S);                                // 自己画的
    if (art.px.empty()) {
        Bitmap32 src;
        if (it.app.aumid.empty()) src = LoadExeIcon(it.app.exe);
        if (src.px.empty()) src = LoadShellIcon(it.app.aumid.empty() ? it.app.exe : L"shell:AppsFolder\\" + it.app.aumid);
        if (!src.px.empty()) art = Adapt(src, S);
    }
    if (art.px.empty()) art = { S, S, vector<uint32_t>((size_t)S * S, 0xFF8E8E93) };
    Bitmap32 o{ P, P, vector<uint32_t>((size_t)P * P) };
    if (bin) { Blit(o, art, m, m); return o; }                    // 回收站不装进方块里，自己立着
    float half = S / 2.f, c = P / 2.f, px = std::max(1.f, S / 54.f);
    for (int y = 0; y < P; y++) for (int x = 0; x < P; x++) {
        float fx = x + .5f - c, fy = y + .5f - c;
        float d = Tile(fx, fy, half), cv = Cover(d), v = std::clamp((fy + half) / S, 0.f, 1.f);
        // 阴影贴得很紧、很淡，只是把图标从底板上托起来一点
        float a1 = std::clamp(1 - Tile(fx, fy - .7f * px, half) / (1.8f * px), 0.f, 1.f);
        float a2 = std::clamp(1 - Tile(fx, fy - 1.6f * px, half) / (m * .9f), 0.f, 1.f);
        uint32_t p = Pm(0, 0, 0, (.13f * a1 * a1 + .09f * a2 * a2) * (1 - cv));
        uint32_t t = 0;
        int ix = x - m, iy = y - m;
        if (ix >= 0 && iy >= 0 && ix < S && iy < S) t = art.px[(size_t)iy * S + ix];
        t = Over(Pm(1, 1, 1, .11f * std::pow(1 - v, 1.6f)), t);              // 上亮下暗的打光
        t = Over(Pm(0, 0, 0, .055f * v * v), t);
        if (d < .5f) {                                                       // 一圈发丝亮边，左上和右下略亮
            float e = .5f * px, gx = Tile(fx + e, fy, half) - Tile(fx - e, fy, half), gy = Tile(fx, fy + e, half) - Tile(fx, fy - e, half);
            float n = std::max(.001f, std::hypot(gx, gy)), q = (gx + gy) * .7071f / n;
            float line = std::clamp(1 - std::abs(-d - .5f * px) / px, 0.f, 1.f);
            t = Over(Pm(1, 1, 1, line * (.10f + .26f * q * q)), t);
        }
        o.px[(size_t)y * P + x] = Over(Mul(t, cv), p);
    }
    return o;
}

static float RoundRect(float x, float y, float hw, float hh, float r) {
    float qx = std::abs(x) - hw + r, qy = std::abs(y) - hh + r;
    // 像素坐标有界，直边无需开方，只有圆角计算距离。
    if (qx <= 0 || qy <= 0) return std::max(qx, qy) - r;
    return std::sqrt(qx * qx + qy * qy) - r;
}

// 底板表面：均匀的一像素亮边 + 几乎看不见的阴影。亮边用“加光”混合（只加亮、不盖色），
// 所以它会带着背后的颜色，不会像一圈白漆。九宫格拉伸，宽度怎么变都不用重画。
Bitmap32 MakeSkin(float s, float radius, float height, float shadow, bool dark, float tint, float depth) {
    int w = (int)(2 * (shadow + radius) + 4), h = (int)(height + 2 * shadow);
    Bitmap32 o{ w, h, vector<uint32_t>((size_t)w * h) };
    float hw = w / 2.f - shadow, hh = height / 2;
    // 表面和向下的投影左右对称，每行只计算一半。
    for (int y = 0; y < h; y++) for (int x = 0; x < (w + 1) / 2; x++) {
        float fx = x + .5f - w / 2.f, fy = y + .5f - h / 2.f;
        float d = RoundRect(fx, fy, hw, hh, radius), in = Cover(d);
        float k = std::clamp(1 - RoundRect(fx, fy - shadow * .12f, hw, hh, radius) / (shadow * .86f), 0.f, 1.f);
        uint32_t p = Pm(0, 0, 0, depth * k * k * k * (1 - in));
        p = Over(dark ? Pm(.13f, .13f, .14f, tint * in) : Pm(1, 1, 1, tint * in), p);
        float line = in * std::clamp(1 - std::abs(-d - .5f * s) / (.75f * s), 0.f, 1.f);
        uint32_t add = (uint32_t)(255 * line * (dark ? .15f : .21f) + .5f), a = p >> 24;
        if (add) {
            uint32_t q = a << 24;
            for (int i = 0; i < 24; i += 8) q |= std::min(255u, ((p >> i) & 255) + add) << i;
            p = q;
        }
        o.px[(size_t)y * w + x] = o.px[(size_t)y * w + w - 1 - x] = p;
    }
    return o;
}

// 先用 4 倍大小画字再缩小，边缘比系统默认的更顺滑，不发虚也不带彩边。
Bitmap32 MakeText(const wstring& text, float px, int weight, uint32_t rgb, int maxW, const wchar_t* font) {
    const int Q = 4;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return { 1, 1, { 0 } };
    HFONT f = CreateFontW(-(int)(px * Q + .5f), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, font);
    if (!f) { DeleteDC(dc); return { 1, 1, { 0 } }; }
    auto of = SelectObject(dc, f);
    RECT r{};
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    int w = std::max(1, std::min((int)(r.right + Q - 1) / Q + 1, maxW)), h = std::max<int>(1, (r.bottom + Q - 1) / Q);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w * Q, -h * Q, 1, 32, BI_RGB };
    uint32_t* bits = nullptr;
    HBITMAP hb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
    auto ob = hb && bits ? SelectObject(dc, hb) : nullptr;
    if (!ob) {
        SelectObject(dc, of);
        if (hb) DeleteObject(hb);
        DeleteObject(f); DeleteDC(dc);
        return { 1, 1, { 0 } };
    }
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    RECT tr{ 0, 0, w * Q, h * Q };
    DrawTextW(dc, text.c_str(), -1, &tr, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    GdiFlush();
    float R = ((rgb >> 16) & 255) / 255.f, G = ((rgb >> 8) & 255) / 255.f, B = (rgb & 255) / 255.f, A = (rgb >> 24) / 255.f;
    Bitmap32 o{ w, h, vector<uint32_t>((size_t)w * h) };
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int sum = 0;
        for (int j = 0; j < Q; j++) for (int i = 0; i < Q; i++) sum += bits[(size_t)(y * Q + j) * w * Q + x * Q + i] & 255;
        o.px[(size_t)y * w + x] = Pm(R, G, B, A * sum / (255.f * Q * Q));
    }
    SelectObject(dc, ob); SelectObject(dc, of);
    DeleteObject(hb); DeleteObject(f); DeleteDC(dc);
    return o;
}

void Blit(Bitmap32& d, const Bitmap32& s, int x, int y) {
    for (int j = 0; j < s.h; j++) for (int i = 0; i < s.w; i++)
        if (x + i >= 0 && y + j >= 0 && x + i < d.w && y + j < d.h) { auto& p = d.px[(size_t)(y + j) * d.w + x + i]; p = Over(s.px[(size_t)j * s.w + i], p); }
}
Bitmap32 MakeRound(int w, int h, float r, uint32_t argb) {
    Bitmap32 o{ w, h, vector<uint32_t>((size_t)w * h) };
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        o.px[(size_t)y * w + x] = Pm(((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f,
            (argb >> 24) / 255.f * Cover(RoundRect(x + .5f - w / 2.f, y + .5f - h / 2.f, w / 2.f, h / 2.f, r)));
    return o;
}
// 把任意图片裁成圆角方块（专辑封面）
Bitmap32 RoundPicture(const Bitmap32& s, int size, float r) {
    if (s.px.empty()) return {};
    int k = std::min(s.w, s.h);
    RECT c{ (s.w - k) / 2, (s.h - k) / 2, (s.w + k) / 2, (s.h + k) / 2 };
    Bitmap32 o = Resample(s, c, size, size);
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
        auto& p = o.px[(size_t)y * size + x];
        p = Mul(p, Cover(RoundRect(x + .5f - size / 2.f, y + .5f - size / 2.f, size / 2.f, size / 2.f, r)));
    }
    return o;
}

Bitmap32 MakeLabel(const wstring& text, float s, bool dark) {
    Bitmap32 t = MakeText(text, 13 * s, FW_MEDIUM, dark ? 0xF5F3F5F7 : 0xF0141A1E, (int)(320 * s));
    int m = (int)(8 * s), px = (int)(12 * s), py = (int)(5 * s), w = t.w + 2 * (px + m), h = t.h + 2 * (py + m);
    Bitmap32 o{ w, h, vector<uint32_t>((size_t)w * h) };
    float hw = w / 2.f - m, hh = h / 2.f - m;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float fx = x + .5f - w / 2.f, fy = y + .5f - h / 2.f, d = RoundRect(fx, fy, hw, hh, hh);
        float k = std::clamp(1 - RoundRect(fx, fy - s, hw, hh, hh) / (m * .85f), 0.f, 1.f), c = Cover(d);
        uint32_t p = Pm(0, 0, 0, .24f * k * k * (1 - c));
        o.px[(size_t)y * w + x] = Over(dark ? Pm(.12f, .13f, .15f, .88f * c) : Pm(.97f, .98f, .99f, .86f * c), p);
    }
    Blit(o, t, m + px, m + py);
    return o;
}

// 运行标记：一个安静的小圆点，浅色模式深色点，深色模式浅色点
Bitmap32 MakeDot(int size, bool dark) {
    Bitmap32 o{ size, size, vector<uint32_t>((size_t)size * size) };
    float c = dark ? 1.f : 0.f;
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++)
        o.px[(size_t)y * size + x] = Pm(c, c, dark ? 1.f : .04f, .86f * Cover(std::hypot(x + .5f - size / 2.f, y + .5f - size / 2.f) - size / 2.f));
    return o;
}

Bitmap32 LoadFileIcon(const wstring& path, int size) {
    Bitmap32 s = LoadShellIcon(path), o{ size, size, vector<uint32_t>((size_t)size * size) };
    // 只有小尺寸的图标，系统会给它套一个大空框放在正中间。认出来就改要 48 像素的那份
    size_t ring = 0;
    for (int y = s.h / 12; y < s.h * 11 / 12; y++) for (int x = s.w / 12; x < s.w * 11 / 12; x++)
        if ((std::abs(x - s.w / 2) > s.w * .3f || std::abs(y - s.h / 2) > s.h * .3f) && (s.px[(size_t)y * s.w + x] >> 24) > 16) ring++;
    if (s.w > 64 && !ring) if (auto t = LoadShellIcon(path, 48); !t.px.empty()) s = std::move(t);
    RECT b{ s.w, s.h, 0, 0 };
    for (int y = 0; y < s.h; y++) for (int x = 0; x < s.w; x++) if ((s.px[(size_t)y * s.w + x] >> 24) > 16) {
        b.left = std::min<LONG>(b.left, x); b.right = std::max<LONG>(b.right, x + 1);
        b.top = std::min<LONG>(b.top, y); b.bottom = std::max<LONG>(b.bottom, y + 1);
    }
    if (b.right <= b.left) return o;
    int w = b.right - b.left, h = b.bottom - b.top, m = std::max(w, h);
    int dw = std::max(1, w * size / m), dh = std::max(1, h * size / m);
    Blit(o, Resample(s, b, dw, dh), (size - dw) / 2, (size - dh) / 2);
    return o;
}

// 卡片亮边：上下亮、两侧淡，像光从上面打在玻璃的厚度上。只加亮，不盖颜色。
// even = true 时四周一样亮，给“跟着鼠标走的光”当模板用。
Bitmap32 MakeRim(float s, float radius, bool even) {
    int n = 2 * (int)std::ceil(radius) + 2;
    Bitmap32 o{ n, n, vector<uint32_t>((size_t)n * n) };
    float h = n / 2.f, w = std::max(1.f, 1.5f * s);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float fx = x + .5f - h, fy = y + .5f - h, d = RoundRect(fx, fy, h, h, radius), in = Cover(d);
        float ny = std::max(0.f, std::abs(fy) - (h - radius)), nx = std::max(0.f, std::abs(fx) - (h - radius));
        float up = ny / std::max(.001f, std::hypot(nx, ny));                      // 1 = 正对上下，0 = 正对左右
        float line = in * std::clamp(1.25f - std::abs(-d - .5f * w) / (.62f * w), 0.f, 1.f), glow = in * std::exp(-std::max(0.f, -d) / (3.4f * s));
        if (even) { o.px[(size_t)y * n + x] = Pm(1, 1, 1, std::clamp(line + .35f * glow, 0.f, 1.f)); continue; }
        // 顶部有细高光，底边柔一些，避免深色壁纸上出现一整圈白框。
        float a = line * (.26f + (fy < 0 ? .62f : .36f) * std::pow(up, 1.4f)) + glow * (.035f + .08f * up);
        uint32_t v = (uint32_t)(255 * std::clamp(a, 0.f, 1.f) + .5f);
        o.px[(size_t)y * n + x] = (v * 6 / 10) << 24 | v << 16 | v << 8 | v;      // 半加光：亮壁纸上也看得见
    }
    return o;
}

static void Box3(vector<float>& v, int w, int h, int r) {        // 三遍方框模糊，接近高斯
    vector<float> t(v.size());
    for (int k = 0; k < 3; k++) {
        for (int y = 0; y < h; y++) { float s = 0; auto at = [&](int x) { return x < 0 || x >= w ? 0.f : v[(size_t)y * w + x]; }; for (int x = -r; x < w; x++) { s += at(x + r) - at(x - r - 1); if (x >= 0) t[(size_t)y * w + x] = s / (2 * r + 1); } }
        for (int x = 0; x < w; x++) { float s = 0; auto at = [&](int y) { return y < 0 || y >= h ? 0.f : t[(size_t)y * w + x]; }; for (int y = -r; y < h; y++) { s += at(y + r) - at(y - r - 1); if (y >= 0) v[(size_t)y * w + x] = s / (2 * r + 1); } }
    }
}
Bitmap32 MakeHalo(const Bitmap32& b, int r, float a) {
    int w = b.w + 2 * r, h = b.h + 2 * r;
    vector<float> v((size_t)w * h);
    for (int y = 0; y < b.h; y++) for (int x = 0; x < b.w; x++) v[(size_t)(y + r) * w + x + r] = (b.px[(size_t)y * b.w + x] >> 24) / 255.f;
    Box3(v, w, h, std::max(1, r / 3));
    Bitmap32 o{ w, h, vector<uint32_t>((size_t)w * h) };
    for (size_t i = 0; i < v.size(); i++) o.px[i] = Pm(0, 0, 0, std::min(1.f, v[i] * a));
    Blit(o, b, r, r);
    return o;
}
Bitmap32 MakeShade(float radius, int m, float a) {
    int n = 2 * (int)std::ceil(radius) + 2 + 2 * m;
    float h = n / 2.f, in = h - m;
    Bitmap32 o{ n, n, vector<uint32_t>((size_t)n * n) };
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float fx = x + .5f - h, fy = y + .5f - h, k = std::clamp(1 - RoundRect(fx, fy - m * .16f, in, in, radius) / (m * .84f), 0.f, 1.f);
        o.px[(size_t)y * n + x] = Pm(0, 0, 0, a * k * k * k * (1 - Cover(RoundRect(fx, fy, in, in, radius))));
    }
    return o;
}
