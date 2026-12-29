#pragma once
#include "common.h"
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Composition.Desktop.h>

namespace wuc = winrt::Windows::UI::Composition;
using winrt::Windows::Foundation::Numerics::float2;
using winrt::Windows::Foundation::Numerics::float3;

struct Look { bool dark = false, battery = false, solid = false, animate = true; };

struct Thumb {                                   // 某个窗口的实时画面，由系统合成器直接提供
    HTHUMBNAIL id{};
    wuc::Visual visual{ nullptr };
};

struct Gfx {
    winrt::Windows::System::DispatcherQueueController queue{ nullptr };
    wuc::Compositor comp{ nullptr };
    wuc::CompositionGraphicsDevice dev{ nullptr };
    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<IDCompositionDesktopDevice> dc;   // 有它才能取窗口实时画面
    bool animate = true;
    void Init();
    void Commit() { if (dc) dc->Commit(); }
    wuc::CompositionSurfaceBrush Brush(const Bitmap32& b);
    wuc::Desktop::DesktopWindowTarget Target(HWND h, bool aboveChildren = true);
    Thumb MakeThumb(HWND dest, HWND src, RECT from, SIZE to);
    static void Free(Thumb& t);
    // 弹簧动画：能被中途打断，接着当前位置继续走
    void Spring(wuc::CompositionObject const& o, const wchar_t* prop, float v, float damping = .82f, int periodMs = 48);
    void Fade(wuc::Visual const& v, float to, int ms, int delay = 0);
    wuc::ExpressionAnimation Expr(const wstring& e, std::initializer_list<std::pair<const wchar_t*, wuc::CompositionObject>> refs);
};
extern Gfx g_gfx;
wuc::CompositionBrush Soften(wuc::CompositionBrush const& in, float blur, float sat, float gain, float lift);

// 磨砂玻璃底板：g 里的 GL / GR 是左右边界，可以随时变化。
class Glass {
public:
    wuc::ContainerVisual root{ nullptr };
    void Build(HWND owner, wuc::CompositionPropertySet const& g, float width, float top, float h, float radius, float s, Look look);
    void SetBehind(const MonitorInfo& mon, float topOnScreen, const vector<HWND>& wins);  // wins 从前到后
    void Drop();
    ~Glass() { Drop(); }
private:
    HWND owner_{};
    float w_ = 0, h_ = 0;
    wuc::ContainerVisual scene_{ nullptr };
    vector<Thumb> thumbs_;
    vector<std::pair<HWND, RECT>> sig_;
};
