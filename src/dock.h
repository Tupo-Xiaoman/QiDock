#pragma once
#include "common.h"
#include "glass.h"

struct DockEvents {                       // Dock 发生的事交给主程序处理
    virtual void OnClick(int index, bool forceNew, POINT above) = 0;
    virtual void OnMenu(int index, POINT pt, HMONITOR mon) = 0;
    virtual bool OnReorder(int from, int to) = 0;
    virtual void OnPick(HWND win, bool close) = 0;
};

class DockView {
public:
    DockView(const MonitorInfo& m, bool main, Look look, DockEvents* ev);
    ~DockView();
    void Sync(const vector<Item>& items);
    void Evaluate(const vector<HWND>& wins);  // 根据窗口位置决定露出还是躲开
    void Hold(int ms);                        // 强制露出一会儿
    void SetMenuOpen(bool on);
    void Bounce(const wstring& key);
    void Raise();
    bool IsMain() const { return main_; }
    LONG Right() const { return visible_ ? mon_.rc.left + (LONG)right_ : LONG_MIN; }
    const MonitorInfo& Monitor() const { return mon_; }

private:
#ifdef QIDOCK_PREVIEW_TEST
    friend struct PreviewFixture;
#endif
    struct Caption {
        wstring text;
        float2 size{};
        wuc::CompositionBrush brush{ nullptr };
        void Set(const wstring& value, const Bitmap32& bmp) {
            auto uploaded = g_gfx.Brush(bmp);
            text = value;
            size = { (float)bmp.w, (float)bmp.h };
            brush = uploaded;
        }
    };
    struct Cell {
        wstring id;
        Item::Kind kind;
        float c = 0;
        bool running = false, active = false;
        wuc::CompositionPropertySet ps{ nullptr };
        wuc::ContainerVisual cell{ nullptr }, scaler{ nullptr }, hop{ nullptr };
        wuc::SpriteVisual glow{ nullptr }, indicator{ nullptr };
        wuc::CompositionBrush icon{ nullptr };
        Caption label;
    };
    static LRESULT CALLBACK InputProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT OnInput(UINT, WPARAM, LPARAM);
    void Metrics(const vector<Item>& items);
    void BuildSkin();
    Cell MakeCell(const Item& it);
    void Layout(bool animate);
    void Show(bool on);
    void PlaceInput();
    LONG HoverTop() const;
    bool InPreview(POINT local) const { return panelFor_ >= 0 && local.y < HoverTop(); }
    void ShapeInput(RECT dock, RECT bounds);
    POINT Above(int i) const;
    void SetHover(bool on);
    void SetLabel(int i);
    int Hit(float x) const;
    int DropIndex(POINT p) const;
    void StartDrag();
    void MoveDrag(POINT p);
    void FinishDrag(int to = -1);
    void OpenPanel(int i, int page = 0);
    void ClosePanel(bool place = true);
    void HighlightTile(POINT local);
    int PanelHit(POINT local, bool* close) const;
    void RefreshBehind();
    void Scalar(wuc::CompositionObject const& o, const wchar_t* prop, float v, int ms, int delay = 0);
    std::wstring PosExpr(const wchar_t* x) const;

    MonitorInfo mon_;
    bool main_, visible_ = false, hover_ = false, edge_ = false, menu_ = false, full_ = false, covered_ = false;
    bool dwell_ = false, drag_ = false, tracking_ = false;
    int press_ = -1, dropIndex_ = -1;
    float pressX_ = 0, dropCenter_ = 0;
    wuc::SpriteVisual heldIcon_{ nullptr }, dropSlot_{ nullptr };
    wuc::CompositionBrush dropBrush_{ nullptr };
    ULONGLONG hold_ = 0;
    Look look_;
    DockEvents* ev_;
    HWND visual_{}, input_{};
    int W_ = 0, H_ = 0;
    float s_ = 1, icon_ = 50, gap_ = 8, pad_ = 8, side_ = 8, sep_ = 16, margin_ = 8, R_ = 130, base_ = 0, left_ = 0, right_ = 0;
    int labelFor_ = -1;
    wstring labelText_;
    vector<Cell> cells_;
    vector<Item> items_;
    wuc::Desktop::DesktopWindowTarget target_{ nullptr };
    wuc::ContainerVisual slide_{ nullptr }, layer_{ nullptr };
    wuc::SpriteVisual skin_{ nullptr }, label_{ nullptr };
    wuc::CompositionBrush dotBrush_{ nullptr }, activeBrush_{ nullptr };
    int dotSize_ = 0, activeWidth_ = 0;
    wuc::CompositionPropertySet p_{ nullptr };
    wuc::CompositionPropertySet g_{ nullptr };
    Glass glass_;
    struct Tile { HWND win; RECT rc; Thumb thumb; DWORD pid{}; };
    vector<Tile> tiles_;
    struct WindowCaption { HWND win; int limit; Caption image; };
    vector<WindowCaption> titles_;
    const Caption& Title(HWND win, int limit, const wstring& fallback);
    wuc::ContainerVisual panel_{ nullptr };
    wuc::SpriteVisual hot_{ nullptr }, x_{ nullptr };
    RECT panelRc_{};
    RECT maskedPanel_{}, maskedDock_{};
    // 仅缓存静态装饰，关闭预览时仍然立即释放实时窗口画面。
    wuc::CompositionBrush previewSkin_{ nullptr }, previewHot_{ nullptr }, previewClose_{ nullptr }, previewCloseHot_{ nullptr };
    float previewHeight_ = 0;
    int panelFor_ = -1, wantPanel_ = -1, hotTile_ = -1, mute_ = -1;
    int page_ = 0, wheel_ = 0;
    HWND pressedTile_{};
    bool pressedClose_ = false, hotClose_ = false;
    vector<HWND> wins_;
    wuc::CompositionEasingFunction ease_{ nullptr }, soft_{ nullptr };
};
