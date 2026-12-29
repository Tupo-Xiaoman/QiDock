// 图形基础 + 液态玻璃。
#include "glass.h"
#include <DispatcherQueue.h>
#include <d2d1effects.h>
#include <windows.graphics.effects.h>
#include <windows.graphics.effects.interop.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.Graphics.Effects.h>
#include <winrt/Windows.Graphics.DirectX.h>

using winrt::Windows::Foundation::TimeSpan;
namespace abi = ABI::Windows::UI::Composition;
Gfx g_gfx;

MIDL_INTERFACE("22118adf-23f1-4801-bcfa-66cbf48cc51b") IInteropCompositorFactoryPartner : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateInteropCompositor(IUnknown*, IUnknown*, REFIID, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CheckEnabled(bool*, bool*) = 0;
};
// 系统内部给任务视图用的接口，没有公开文档；取不到时自动退回普通磨砂。
using ThumbVisualFn = HRESULT(WINAPI*)(HWND, HWND, DWORD, DWM_THUMBNAIL_PROPERTIES*, void*, void**, HTHUMBNAIL*);
static ThumbVisualFn s_thumb;

static TimeSpan Ms(int ms) { return std::chrono::duration_cast<TimeSpan>(std::chrono::milliseconds(ms)); }

void Gfx::Init() {
    DispatcherQueueOptions o{ sizeof o, DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE };
    winrt::check_hresult(CreateDispatcherQueueController(o,
        reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(queue))));
    // 只用来上传几张小图，软件设备足够，省掉加载独显驱动的几十 MB 内存
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr));
    s_thumb = (ThumbVisualFn)GetProcAddress(LoadLibraryW(L"dwmapi.dll"), MAKEINTRESOURCEA(147));
    if (auto f = winrt::get_activation_factory<wuc::Compositor>().try_as<IInteropCompositorFactoryPartner>(); f && s_thumb) {
        winrt::com_ptr<::IUnknown> u;
        if (SUCCEEDED(f->CreateInteropCompositor(d3d.get(), nullptr, __uuidof(::IUnknown), u.put_void()))) {
            comp = u.try_as<wuc::Compositor>();
            if (comp) u->QueryInterface(IID_PPV_ARGS(dc.put()));
        }
    }
    if (!comp || !dc) { dc = nullptr; comp = wuc::Compositor(); }
    winrt::com_ptr<abi::ICompositionGraphicsDevice> gd;
    winrt::check_hresult(comp.as<abi::ICompositorInterop>()->CreateGraphicsDevice(d3d.get(), gd.put()));
    dev = gd.as<wuc::CompositionGraphicsDevice>();
}

wuc::CompositionSurfaceBrush Gfx::Brush(const Bitmap32& b) {
    using namespace winrt::Windows::Graphics::DirectX;
    auto surf = dev.CreateDrawingSurface({ (float)b.w, (float)b.h }, DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
    auto in = surf.as<abi::ICompositionDrawingSurfaceInterop>();
    winrt::com_ptr<ID3D11Texture2D> tex;
    POINT off{};
    winrt::check_hresult(in->BeginDraw(nullptr, __uuidof(ID3D11Texture2D), tex.put_void(), &off));
    winrt::com_ptr<ID3D11DeviceContext> ctx;
    d3d->GetImmediateContext(ctx.put());
    D3D11_BOX box{ (UINT)off.x, (UINT)off.y, 0, (UINT)(off.x + b.w), (UINT)(off.y + b.h), 1 };
    ctx->UpdateSubresource(tex.get(), 0, &box, b.px.data(), b.w * 4, 0);
    winrt::check_hresult(in->EndDraw());
    auto br = comp.CreateSurfaceBrush(surf);
    br.Stretch(wuc::CompositionStretch::Fill);
    return br;
}

wuc::Desktop::DesktopWindowTarget Gfx::Target(HWND h, bool aboveChildren) {
    BOOL on = TRUE;
    DwmSetWindowAttribute(h, DWMWA_USE_HOSTBACKDROPBRUSH, &on, sizeof on);
    wuc::Desktop::DesktopWindowTarget t{ nullptr };
    winrt::check_hresult(comp.as<abi::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(h, aboveChildren,
        reinterpret_cast<abi::Desktop::IDesktopWindowTarget**>(winrt::put_abi(t))));
    return t;
}

Thumb Gfx::MakeThumb(HWND dest, HWND src, RECT from, SIZE to) {
    Thumb t;
    if (!dc) return t;
    DWM_THUMBNAIL_PROPERTIES p{};
    p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | 0x4000000;
    p.opacity = 255;
    p.fVisible = TRUE;
    p.rcSource = from;
    p.rcDestination = { 0, 0, to.cx, to.cy };
    winrt::com_ptr<::IUnknown> v;
    if (SUCCEEDED(s_thumb(dest, src, 2, &p, dc.get(), v.put_void(), &t.id)) && v) t.visual = v.try_as<wuc::Visual>();
    if (t.id && !t.visual) Free(t); // 系统分配了缩略图但未提供可合成的画面
    return t;
}
void Gfx::Free(Thumb& t) {
    if (t.visual) if (auto p = t.visual.Parent()) p.Children().Remove(t.visual);
    t.visual = nullptr;
    if (t.id) DwmUnregisterThumbnail(t.id);
    t.id = {};
}

void Gfx::Spring(wuc::CompositionObject const& o, const wchar_t* prop, float v, float damping, int periodMs) {
    if (!animate) {
        auto a = comp.CreateScalarKeyFrameAnimation();
        a.InsertKeyFrame(1, v);
        a.Duration(Ms(1));
        o.StartAnimation(prop, a);
        return;
    }
    auto a = comp.CreateSpringScalarAnimation();
    a.FinalValue(v);
    a.DampingRatio(damping);
    a.Period(Ms(periodMs));
    o.StartAnimation(prop, a);
}
void Gfx::Fade(wuc::Visual const& v, float to, int ms, int delay) {
    auto a = comp.CreateScalarKeyFrameAnimation();
    a.InsertKeyFrame(1, to, comp.CreateCubicBezierEasingFunction({ .3f, 0.f }, { .3f, 1.f }));
    a.Duration(Ms(animate ? std::max(ms, 1) : 1));
    if (animate && delay) a.DelayTime(Ms(delay));
    v.StartAnimation(L"Opacity", a);
}
wuc::ExpressionAnimation Gfx::Expr(const wstring& e, std::initializer_list<std::pair<const wchar_t*, wuc::CompositionObject>> refs) {
    auto a = comp.CreateExpressionAnimation(e);
    for (auto& [k, o] : refs) a.SetReferenceParameter(k, o);
    return a;
}

// ---- 高斯模糊 + 饱和度：描述一个 D2D 效果给系统合成器执行 ----
namespace wge = winrt::Windows::Graphics::Effects;
struct Effect : winrt::implements<Effect, wge::IGraphicsEffect, wge::IGraphicsEffectSource, ABI::Windows::Graphics::Effects::IGraphicsEffectD2D1Interop> {
    GUID id; vector<winrt::Windows::Foundation::IInspectable> props; wge::IGraphicsEffectSource src{ nullptr }; winrt::hstring name;
    winrt::hstring Name() { return name; }
    void Name(winrt::hstring const& n) { name = n; }
    IFACEMETHODIMP GetEffectId(GUID* g) noexcept override { *g = id; return S_OK; }
    IFACEMETHODIMP GetNamedPropertyMapping(LPCWSTR, UINT*, ABI::Windows::Graphics::Effects::GRAPHICS_EFFECT_PROPERTY_MAPPING*) noexcept override { return E_INVALIDARG; }
    IFACEMETHODIMP GetPropertyCount(UINT* n) noexcept override { *n = (UINT)props.size(); return S_OK; }
    IFACEMETHODIMP GetProperty(UINT i, ABI::Windows::Foundation::IPropertyValue** v) noexcept override {
        if (i >= props.size()) return E_BOUNDS;
        return props[i].as<::IUnknown>()->QueryInterface(__uuidof(ABI::Windows::Foundation::IPropertyValue), (void**)v);
    }
    IFACEMETHODIMP GetSourceCount(UINT* n) noexcept override { *n = 1; return S_OK; }
    IFACEMETHODIMP GetSource(UINT, ABI::Windows::Graphics::Effects::IGraphicsEffectSource** s) noexcept override {
        winrt::copy_to_abi(src, *(void**)s);
        return S_OK;
    }
};
// out = 饱和度(sat) × gain + lift
wuc::CompositionBrush Soften(wuc::CompositionBrush const& in, float blur, float sat, float gain, float lift) {
    using PV = winrt::Windows::Foundation::PropertyValue;
    try {
        const float lr = .2126f * (1 - sat), lg = .7152f * (1 - sat), lb = .0722f * (1 - sat);
        float m[20] = {
            (lr + sat) * gain, lr * gain, lr * gain, 0,
            lg * gain, (lg + sat) * gain, lg * gain, 0,
            lb * gain, lb * gain, (lb + sat) * gain, 0,
            0, 0, 0, 1,
            lift, lift, lift, 0 };
        auto a = winrt::make_self<Effect>();
        a->id = CLSID_D2D1ColorMatrix;
        a->props = { PV::CreateSingleArray(m), PV::CreateUInt32(1), PV::CreateBoolean(true) };
        a->src = wuc::CompositionEffectSourceParameter(L"in");
        auto b = winrt::make_self<Effect>();
        b->id = CLSID_D2D1GaussianBlur;
        b->props = { PV::CreateSingle(blur), PV::CreateUInt32(1), PV::CreateUInt32(1) };   // 边缘用硬边，避免发黑
        b->src = a.as<wge::IGraphicsEffectSource>();
        auto br = g_gfx.comp.CreateEffectFactory(b.as<wge::IGraphicsEffect>()).CreateBrush();
        br.SetSourceParameter(L"in", in);
        return br;
    } catch (winrt::hresult_error const&) { return in; }
}

void Glass::Build(HWND owner, wuc::CompositionPropertySet const& g, float width, float top, float h, float radius, float s, Look look) {
    auto& c = g_gfx.comp;
    owner_ = owner; w_ = width; h_ = h;
    root = c.CreateContainerVisual();
    auto num = [](float v) { return std::to_wstring(v); };
    auto layer = [&](float t) {                      // 一块往里缩 t 像素的圆角区域
        auto k = c.CreateContainerVisual();
        k.Offset({ 0, top + t, 0 });
        k.StartAnimation(L"Offset.X", g_gfx.Expr(L"g.GL+" + num(t), { { L"g", g } }));
        auto we = g_gfx.Expr(L"g.GR-g.GL-" + num(2 * t), { { L"g", g } });
        k.Size({ 0, h - 2 * t });
        k.StartAnimation(L"Size.X", we);
        auto clip = c.CreateRectangleClip();
        clip.Bottom(h - 2 * t);
        clip.StartAnimation(L"Right", we);
        float2 r{ std::max(1.f, radius - t), std::max(1.f, radius - t) };
        clip.TopLeftRadius(r); clip.TopRightRadius(r); clip.BottomLeftRadius(r); clip.BottomRightRadius(r);
        k.Clip(clip);
        root.Children().InsertAtTop(k);
        return k;
    };
    if (look.solid) return;                           // 用户在系统里关掉了透明效果
    if (!g_gfx.dc) {
        auto k = layer(0);
        auto sp = c.CreateSpriteVisual();
        sp.RelativeSizeAdjustment({ 1, 1 });
        sp.Brush(c.CreateHostBackdropBrush());
        k.Children().InsertAtTop(sp);
        return;
    }
    scene_ = c.CreateContainerVisual();
    scene_.Size({ width, h });
    auto vs = c.CreateVisualSurface();
    vs.SourceVisual(scene_);
    vs.SourceSize({ width, h });
    auto raw = c.CreateSurfaceBrush(vs);
    raw.Stretch(wuc::CompositionStretch::Fill);
    // 一整块安静的磨砂：数值来自真机截图，相当于盖一层约 16% 的白，背后的颜色仍然透得出来。
    // 边缘不做弯折——真机上几乎看不见，做重了反而像塑料壳。
    auto k = layer(0);
    auto sp = c.CreateSpriteVisual();
    sp.Size({ width, h });
    sp.StartAnimation(L"Offset.X", g_gfx.Expr(L"-g.GL", { { L"g", g } }));
    sp.Brush(look.dark ? Soften(raw, 14 * s, 1.4f, .72f, .06f) : Soften(raw, 14 * s, 1.35f, .89f, .155f));
    k.Children().InsertAtTop(sp);
}

void Glass::Drop() {
    for (auto& t : thumbs_) Gfx::Free(t);
    thumbs_.clear();
    sig_.clear();
}

void Glass::SetBehind(const MonitorInfo& mon, float topOnScreen, const vector<HWND>& wins) {
    if (!scene_) return;
    RECT me{ mon.rc.left, (LONG)topOnScreen, mon.rc.left + (LONG)w_, (LONG)(topOnScreen + h_) }, x;
    vector<std::pair<HWND, RECT>> sig;
    HWND desk = FindWindowW(L"Progman", nullptr);
    RECT dr{};
    if (desk && GetWindowRect(desk, &dr) && IntersectRect(&x, &dr, &me)) sig.push_back({ desk, dr });
    for (auto i = wins.rbegin(); i != wins.rend(); ++i) {
        if (IsIconic(*i)) continue;
        RECT r = FrameRect(*i);
        if (IntersectRect(&x, &r, &me)) sig.push_back({ *i, r });
    }
    if (sig.size() == sig_.size() && std::equal(sig.begin(), sig.end(), sig_.begin(), [](auto& a, auto& b) { return a.first == b.first && EqualRect(&a.second, &b.second); })) return;
    Drop();
    sig_ = sig;
    for (auto& [h, r] : sig) {
        IntersectRect(&x, &r, &me);
        RECT from{ x.left - r.left, x.top - r.top, x.right - r.left, x.bottom - r.top };
        auto t = g_gfx.MakeThumb(owner_, h, from, { x.right - x.left, x.bottom - x.top });
        if (!t.visual) continue;
        t.visual.Offset({ (float)(x.left - me.left), (float)(x.top - me.top), 0 });
        scene_.Children().InsertAtTop(t.visual);
        thumbs_.push_back(t);
    }
}
