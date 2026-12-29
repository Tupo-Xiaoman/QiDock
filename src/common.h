#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "logic.h"

using std::wstring;
using std::vector;

struct PathLess {
    bool operator()(const wstring& a, const wstring& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

struct AppInfo {
    wstring key;    // 小写的程序路径，或商店应用的标识
    wstring exe, args, dir, aumid, name;
};

struct Item {
    enum Kind { Start, Search, App, Sep, Tray, Calendar, Trash, Studio } kind = App;
    AppInfo app;
    bool pinned = false;
    bool active = false;
    vector<HWND> wins;
};

struct MonitorInfo : logic::Screen {
    wstring device, name;
    RECT rc{};
    HMONITOR handle{};
    UINT dpi = 96;
};

struct Bitmap32 {               // 预乘 alpha 的 BGRA，自上而下
    int w = 0, h = 0;
    vector<uint32_t> px;
};

// config.cpp
struct Config {
    wstring path;
    int size = 50;
    bool alwaysShow = false;
    vector<AppInfo> pins;
    vector<wstring> dockOrder;
    bool SaveDockOrder(const vector<wstring>& order);
    vector<wstring> homes;
    bool firstRun = false;
    // 桌面小组件
    bool desk = true, oldIcons = false, made = false;
    struct Card { int uid, w, h; };           // uid：0–7 是小组件，100 + 盒子编号 是收纳盒；宽高以半格计
    vector<Card> cards;                        // 桌面上有哪些卡片、各是什么大小
    std::map<wstring, wstring> places;         // 每块屏各记各的摆法
    struct Box { int id; wstring name; vector<wstring> items; };
    vector<Box> boxes;
    // 散放的文件独立保存。坐标为屏幕中心点的万分比，-1 由当前屏幕寻找空位。
    struct Loose { wstring path; int x = -1, y = -1; };
    vector<Loose> loose;
    struct DesktopView {
        int size = 1, sort = 0;
        bool snap = true, arrange = false, show = true, collect = false;
        bool singleOpen = false;
    } view;
    int inbox = 0;                             // 桌面上新出现的东西放进哪个盒子
    vector<std::pair<bool, wstring>> todo;
    int focusMin = 25, countTo = 0;
    // 外观
    struct Style {
        int ink = 0;                           // 0 跟着壁纸自动 1 白字 2 黑字
        int clear = 78, blur = 3, radius = 32, rim = 100, scale = 100, accent = 0, clock = 0;
        int tray = 1;                          // 右下角的时间和系统图标：0 不要 1 一直在 2 有窗口时让开
        bool names = true, light = true, wave = true, lock = false, island = true, day = false;
        bool customPanels = false;                 // 只在明确选择简版面板后才替代系统入口
    } style;
    Box* FindBox(int id) { for (auto& b : boxes) if (b.id == id) return &b; return nullptr; }
    bool SaveStyle();
    bool SaveBoxes(bool includeDesk = false, bool includeSurface = false);
    bool SaveSurface();
    bool SaveDesk(bool includeLayout = false);
    bool InitPath();
    bool Load();
    bool Save();
    // 上次成功读取或提交的原文。其他程序改过配置时，拒绝用旧内容覆盖它。
    wstring saved;
    void (*saveError)() = nullptr;
    int TaskbarDirty();                       // -2 无法读取，-1 干净，0..3 是原任务栏状态
    bool SetTaskbarDirty(int original);
};
extern Config g_cfg;

// apps.cpp
bool IsAppWindow(HWND h);
AppInfo AppOfWindow(HWND h);
wstring WindowTitle(HWND h);
RECT FrameRect(HWND h);
vector<HWND> AppWindows();
void Launch(const AppInfo& a);
void ActivateWindow(HWND h);
vector<AppInfo> TaskbarPins();
wstring AppName(const AppInfo& a);

// icons.cpp
Bitmap32 MakeIcon(const Item& it, int size);
Bitmap32 Resample(const Bitmap32& s, RECT src, int w, int h);
Bitmap32 MakeSkin(float s, float radius, float height, float shadow, bool dark, float tint, float depth);
Bitmap32 MakeLabel(const wstring& text, float s, bool dark);
Bitmap32 MakeDot(int size, bool dark);
Bitmap32 MakeText(const wstring& text, float px, int weight, uint32_t argb, int maxW, const wchar_t* font = L"Microsoft YaHei UI");
Bitmap32 MakeRound(int w, int h, float r, uint32_t argb);
Bitmap32 RoundPicture(const Bitmap32& s, int size, float r);
Bitmap32 LoadFileIcon(const wstring& path, int size);              // 桌面文件的图标，去掉四周空白
Bitmap32 MakeRim(float s, float radius, bool even);                  // 玻璃卡片的亮边，九宫格用
Bitmap32 MakeHalo(const Bitmap32& b, int r, float a);                // 给字和图标垫一层柔和的影子，四周各多出 r 像素
Bitmap32 MakeShade(float radius, int spread, float a);               // 卡片外面的影子，九宫格用
void Blit(Bitmap32& dst, const Bitmap32& src, int x, int y);

// art.cpp
Bitmap32 DrawGlyph(wchar_t code, int size, uint32_t argb);   // 圆润的实心按钮图形；没有就返回空图
Bitmap32 DrawArt(const Item& it, int size);          // 自己画的图标；没有就返回空图

// displays.cpp
vector<MonitorInfo> QueryMonitors();
void SnapshotWindows(const wstring& scene);
void RestoreWindows(const wstring& scene);
void RescueWindows();

// Windows 自己的桌面图标。只改变可见性。
namespace deskicons { void Hide(); void Show(); }

// taskbar.cpp
namespace taskbar {
    bool Hide();
    void Restore(bool keepGuard = false);
    void Reveal(bool on);
    bool Revealed();
    bool IsTaskbar(HWND h);
    void HideAgain();
    bool TrayOpen();
    void ToggleTray(POINT at, bool below, HWND notify, UINT failMsg);   // 后台图标面板；打不开时发 failMsg
    int RunGuard(DWORD pid);
    bool StartGuard(HWND notify);
}
