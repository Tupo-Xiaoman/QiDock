#pragma once
#include "widgets.h"

struct StudioHost {                          // 工作台要动主程序的地方
    std::function<Desk*()> desk;
    std::function<void()> rebuild;           // 整个重来（Dock 大小、开关灵动岛和桌面）
    std::function<bool()> autostart; std::function<void()> flipAutostart;
    std::function<void()> quit, moved;       // moved：窗口开关或移动了，Dock 要重新看一眼
};

// 桌面工作台：一个普通的 App 窗口。打开时才存在，关掉就全部释放。
class Studio {
public:
    Studio(StudioHost host, const MonitorInfo& m, Look look, HWND owner, UINT closed);
    ~Studio();
    HWND Window() const { return hwnd_; }
    void Refresh();                          // 桌面变了，重画当前这一页
    void DeskGone();                         // 桌面马上要重建，先松手
private:
    struct Spot {
        RECT rc; std::function<void()> click; std::function<void(float, bool)> slide;      // slide(0..1, 松手了吗)
        wuc::SpriteVisual hot{ nullptr };
    };
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT On(UINT, WPARAM, LPARAM);
    void Go(int page);
    void PageDesk(); void PageStyle(); void PageBoxes(); void PageDock(); void PageMore();
    void Head(const wchar_t* title, const wchar_t* sub);
    // 控件
    float P(float v) const { return std::round(v * s_); }
    uint32_t Ink(int a = 255) const { return (uint32_t)a << 24 | (look_.dark ? 0xFFFFFFu : 0x15181Du); }
    uint32_t Face() const { return look_.dark ? 0x16FFFFFF : 0x9CFFFFFF; }
    wuc::SpriteVisual Put(wuc::ContainerVisual const& to, const Bitmap32& b, float x, float y);
    wuc::SpriteVisual Text(const wstring& t, float px, int weight, uint32_t argb, float x, float y, int align = 0, float maxW = 700, const wchar_t* font = nullptr);
    wuc::SpriteVisual Box(float x, float y, float w, float h, float r, uint32_t argb, wuc::ContainerVisual to = nullptr);
    void Tap(float x, float y, float w, float h, float r, std::function<void()> f);
    void Button(const wstring& t, float x, float y, float w, bool strong, std::function<void()> f);
    void Toggle(float x, float y, bool on, std::function<void(bool)> f);
    void Row(const wstring& t, const wstring& sub, float y, bool on, std::function<void(bool)> f);
    void Segment(float x, float y, float w, const vector<wstring>& v, int now, std::function<void(int)> f);
    void Slider(const wstring& t, float x, float y, float w, int lo, int hi, int now, const wchar_t* unit, std::function<void(int, bool)> f);
    void Pane(float x, float y, float w, float h, float r, RECT from);       // 一块实时桌面
    void Scene();
    int SpotAt(POINT p);

    StudioHost host_;
    Look look_;
    HWND hwnd_{}, owner_{}; UINT closed_ = 0;
    float s_ = 1, textW_ = 0;
    int page_ = 0, boxTop_ = 0; bool sure_ = false, dirty_ = false;
    int confirmBox_ = -1;
    ULONGLONG confirmUntil_ = 0;
    wuc::Desktop::DesktopWindowTarget target_{ nullptr };
    wuc::ContainerVisual root_{ nullptr }, side_{ nullptr }, body_{ nullptr }, to_{ nullptr }, scene_{ nullptr };
    wuc::SpriteVisual pill_{ nullptr };
    vector<Thumb> thumbs_; Thumb wall_;
    vector<Spot> nav_, spots_;
    int hot_ = -1, press_ = -1; bool tracking_ = false;
    RECT map_{}; RECT mapFrom_{}; bool mapDown_ = false;
};
