#pragma once
#include "glass.h"
#include <functional>

struct MediaInfo {
    bool has = false, playing = false;
    wstring title, artist;
    Bitmap32 art;
    double pos = 0, len = 0;
    ULONGLONG at = 0;               // 读到进度的时刻
};

// 系统里的声音和音乐。变化都由系统主动通知，不轮询。
struct Sound {
    static int ServeMedia(HANDLE changed); // 仅 --media 辅助进程调用
    void Init(HWND notify, UINT volMsg, UINT mediaMsg);
    void Close();
    void Rebind();
    float Level(bool* mute);
    void SetLevel(float v);
    void ToggleMute();
    MediaInfo Media();
    void Command(int c);            // -1 上一首，0 播放/暂停，1 下一首
    void Refresh();
    void Seek(double sec);
};
extern Sound g_sound;

class Island {
public:
    Island(const MonitorInfo& m, Look look);
    ~Island();
    void Evaluate(const vector<HWND>& wins);
    void Notify(const wchar_t* glyph, const wstring& text, float bar = -1, uint32_t color = 0xFFFFFFFF, int ms = 2200);
    void MediaChanged();
    void VolumeChanged();
    void Tick();                    // 每分钟一次
    std::function<void(int)> onAction;   // 1 快捷设置 2 通知 3 原任务栏
private:
    enum State { Sliver, Idle, Toast, Open };
    struct Button { int id; RECT rc; wuc::SpriteVisual hot{ nullptr }; };
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT On(UINT, WPARAM, LPARAM);
    void Go(State s);
    void Render(State s);
    wuc::SpriteVisual Put(wuc::ContainerVisual const& to, const Bitmap32& b, float x, float y);
    void Place();
    void Resize(float w, float h, float r);
    void AddButton(int id, const wchar_t* glyph, float cx, float cy, float size, float box, uint32_t plate = 0);
    void UpdateVolumeBar(float v);

    MonitorInfo mon_;
    Look look_;
    float s_ = 1;
    int W_ = 0, H_ = 0;
    HWND visual_{}, input_{};
    State state_ = Idle, base_ = Idle;
    bool full_ = false, covered_ = false, in_ = false, tracking_ = false, dragVol_ = false;
    float w_ = 0, h_ = 0;
    wuc::Desktop::DesktopWindowTarget target_{ nullptr };
    wuc::CompositionPropertySet p_{ nullptr };
    wuc::ContainerVisual body_{ nullptr }, content_{ nullptr }, slide_{ nullptr };
    wuc::SpriteVisual volFill_{ nullptr }, volText_{ nullptr };
    vector<Button> btns_;
    int hot_ = -1;
    RECT vol_{};
    struct { wstring glyph, text; float bar; uint32_t color; int ms; } toast_{};
    MediaInfo media_;
    wstring lastTrack_;
};
