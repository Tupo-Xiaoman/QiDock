#pragma once
#include <thread>
#include "island.h"

int NetState();                              // 0 没网 1 网线 2–5 无线信号一到四格

// 右下角的系统时间和图标。面板由主窗口根据玻璃开关选择。
// 桌面空着时是两行小字；下面有窗口时缩成贴着屏幕底边的一小条，尽量不挡东西。
class Tray {
public:
    Tray(const MonitorInfo& m, Look look);
    ~Tray();
    void Evaluate(const vector<HWND>& wins, LONG dockRight);     // dockRight：Dock 右边缘，没显示时给很小的数
    void Render();
    void Minute() { Render(); if (shown_) AskNet(); }        // 每分钟一次
    enum { Quick = 1, Notify, More, Rebuild };
    std::function<void(int, POINT)> onAction;
private:
    struct Part { int id; RECT rc; wuc::SpriteVisual hot{ nullptr }; };
    enum { Ime = 10 };
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT On(UINT, WPARAM, LPARAM);
    void Show(bool on);
    void Look1();                            // 看看背后的壁纸是亮是暗
    void AskNet();
    bool ReadIme();
    void FlipIme();
    int At(POINT p);

    MonitorInfo mon_;
    Look look_;
    float s_ = 1;
    int W_ = 0, H_ = 0, right_ = 0;
    HWND visual_{}, input_{};
    wuc::Desktop::DesktopWindowTarget target_{ nullptr };
    wuc::ContainerVisual root_{ nullptr }, body_{ nullptr };
    vector<Part> parts_;
    int hot_ = -1, net_ = 1, wide_ = 0;
    bool slim_ = false, covered_ = false, plate_ = false, shown_ = false, full_ = false, day_ = false, peek_ = false, tracking_ = false, seen_ = false;
    wstring ime_; DWORD lastInput_ = 0;
    void* watch_ = nullptr;
    std::jthread netWorker_;
    bool querying_ = false, again_ = false;
};
