#pragma once
#include "glass.h"
#include "island.h"
#include <functional>
#include <list>
#include <mutex>
#include <thread>
#include <shellapi.h>

// 正在播放的声音的音浪。只有“在放歌”并且“桌面看得见”时才工作。
struct Spectrum {
    static constexpr int N = 64;
    void Start(HWND notify, UINT msg);
    void Stop();
    void Read(float* out);                   // N 个 0..1 的高度
};
extern Spectrum g_spec;

struct PerfNow { float cpu = 0, gpu = 0, mem = 0, memUsed = 0, memAll = 0; double down = 0, up = 0; int battery = -1; bool charging = false; };
PerfNow ReadPerf();                          // 与上一次调用之间的平均值

namespace iconhelper { int Serve(int px); int Bright(int l, int t, int r, int b); }   // 以 --icons 启动时做的事

// 弹一个系统自带的输入框（中文输入法才正常）。回车或点别处算确定，Esc 算取消。
void AskText(HWND owner, RECT at, float px, const wstring& now, const wchar_t* hint, std::function<void(const wstring&)> done, int selectEnd = -1);
LRESULT AskColor(HDC dc);
extern const uint32_t kAccents[8];

// 桌面：贴在壁纸上的一层玻璃卡片。窗口永远在最底下，不会挡住任何软件。
class Desk {
#ifdef QIDOCK_DESKTOP_TEST
    friend struct DesktopFixture;
#endif
public:
    Desk(const MonitorInfo& m, Look look, float dockTop);
    ~Desk();
    void Evaluate(const vector<HWND>& wins);
    void MediaChanged();
    void Tick();
    const logic::FocusSession& FocusState() const { return focus_; }
    void RestoreFocus(const logic::FocusSession& session);
    void AudioDeviceChanged();
    std::function<void(const wchar_t*, const wstring&, uint32_t)> onNotify;
    std::function<void()> onStudio, onChanged;   // 打开工作台；桌面内容变了
    enum Kind { Clock, Calendar, Boxes, Music, Perf, Todo, Focus, Count, Kinds };
    enum Size { S, M, L, T, Free };              // Free：自己拉出来的大小
    static const wchar_t* Name(int kind);
    static vector<int> Sizes(int kind);

    // 给“桌面工作台”用的
    HWND Window() const { return visual_; }
    SIZE Extent() const { return { W_, H_ }; }
    const MonitorInfo& Monitor() const { return mon_; }
    bool Day() const { return day_; }
    void Mouse(UINT m, POINT p, WPARAM w = 0);   // 在缩小版桌面上的操作，原样转过来
    void SetEdit(bool on);
    void Watch(bool on);                         // 工作台正开着缩小版桌面，就算被窗口盖住也继续更新
    bool Editing() const { return edit_; }
    bool Has(int uid) { return At(uid) != nullptr; }
    int SizeOf(int uid) { auto* c = At(uid); return c && c->size != Free ? c->size : -1; }
    void Add(int uid, int size = -1);
    int NewBox(const wstring& name, int gx = -1, int gy = -1);
    void DeleteBox(int id);
    void Remove(int uid);
    void Resize(int uid, int size);
    LPCWSTR Cursor(POINT p, bool remote);        // 这一点上该是什么鼠标指针（边上是拉伸箭头）
    void Tint();                                 // 只换玻璃，拖滑块时用
    void Rebuild();                              // 连文字一起重画
    void Reset();                                // 摆回默认位置
    void RefreshItems();                         // 只检查新入口，保留手工分组和顺序
    void SyncDesktop();
    void SetNative(bool native);
    void RenameBox(int id);
    vector<wstring> Shown(int box);              // 盒子里现在看得见的图标
    vector<AppInfo> SearchItems() const;

private:
    struct Cell {
        wstring path;
        wuc::ContainerVisual v{ nullptr };
        wuc::SpriteVisual icon{ nullptr }, mark{ nullptr };
        RECT bounds{};         // 网格中的图标和名称范围，尚未扣除滚动量
        bool marked = false;
    };
    struct Card {
        int uid = 0; Kind kind = Clock; int box = -1, size = M;
        bool popup = false;
        int gx = 0, gy = 0, gw = 2, gh = 2;         // 以半格计
        float x = 0, y = 0, w = 0, h = 0;
        wuc::ContainerVisual root{ nullptr }, pane{ nullptr }, body{ nullptr }, tools{ nullptr };
        wuc::SpriteVisual fill{ nullptr }, rim{ nullptr }, glow{ nullptr }, shade{ nullptr }, sheen{ nullptr }; wuc::CompositionMaskBrush mask{ nullptr };
        wuc::RectangleClip clip{ nullptr }; wuc::CompositionVisualSurface behind{ nullptr }; wuc::ContainerVisual view{ nullptr }, tail{ nullptr };
        bool day = false, judged = false; float lo = .5f, hi = .5f;      // 背后的壁纸亮不亮（用黑字还是白字），最暗和最亮大概多少
        float w0 = 0, h0 = 0, zoom = 1;            // 内容是按多大画的；放大了几倍
        vector<Cell> cells; float scroll = 0, maxScroll = 0;
        wuc::ContainerVisual grid{ nullptr }; wuc::SpriteVisual thumb{ nullptr };
    };
    struct Shelf { int n; float cw, rh; };
    Shelf ShelfOf(Card& c);
    struct Zone { int uid, id; RECT rc; wuc::SpriteVisual hot{ nullptr }; };
    struct File {
        wstring name;
        wuc::CompositionSurfaceBrush icon{ nullptr };
        bool asked = false, gone = false, folder = false;
        ULONGLONG bytes = 0, modified = 0, identity = 0;
        DWORD volume = 0;
    };
    struct Tile {
        wstring path;
        RECT rc{};
        wuc::ContainerVisual root{ nullptr };
        wuc::SpriteVisual icon{ nullptr }, mark{ nullptr };
    };
    using Selection = std::set<wstring, PathLess>;
    void DrawSurface(bool commit = false);
    void MarkSelection();
    void SortSurface();
    void BackgroundMenu(POINT p, bool folder = false);
    void FileMenu(POINT p, const char* verb = nullptr);
    void RecycleItems(const vector<wstring>& paths);
    void BoxFileMenu(int box, wstring path, POINT p);
    HWND FileOwner();
    void FileAction(const vector<wstring>& paths, POINT p, int box, const char* verb = nullptr);
    void ClearBoxSelection();
    void MarkBoxSelection();
    void SyncFileFocus();
    RECT BoxViewport(const Card& card) const;
    RECT VisibleCell(const Card& card, const Cell& cell) const;
    void UpdateMarquee(POINT p);
    void ClickBoxFile(Card& card, int cell, POINT p, WPARAM modifiers);
    void ShowCell(Card& card, int index);
    bool BoxKey(WPARAM key);
    void ReturnFiles(const vector<wstring>& paths, int box);
    HWND boxOwner_ = nullptr;
    int fileBox_ = -1;
    Selection boxSelection_;
    wstring boxAnchor_, lastBoxPath_;
    POINT lastBoxPoint_{};
    ULONGLONG lastBoxClick_ = 0;
    void RenameFile(wstring path, vector<wstring> group = {});
    void ReturnFile(const wstring& path, int box);
    void SurfaceKey(WPARAM key);
    bool SurfaceInput(UINT m, WPARAM w, POINT p);
    void EndSelection(bool drop, POINT p);
    void PasteAt(POINT p, int box = -1);
    vector<wstring> Selected() const;
    wuc::ContainerVisual floor_{ nullptr };
    wuc::SpriteVisual marquee_{ nullptr };
    vector<Tile> tiles_;
    Selection selected_, beforeSelect_, beforeBoxes_;
    int marqueeScope_ = -1;      // -1 从桌面开始，可跨盒子；否则只框起点所在的网格
    WPARAM marqueeKeys_ = 0;
    wstring anchor_, pressed_, doublePath_, rename_, hoverFile_;
    ULONGLONG doubleTime_ = 0;
    bool selecting_ = false, moving_ = false, collapse_ = false;
    POINT start_{}, requested_{ -1, -1 };
    int targetBox_ = -1, page_ = 0, pages_ = 1;
    ULONGLONG pasteUntil_ = 0;
    int iconPx_ = 0;

    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT On(UINT, WPARAM, LPARAM);
    // 摆放
    void Metrics();
    void Defaults();
    void LoadPlaces();
    void SavePlaces(bool withBoxes = false);
    Card& NewCard(int uid, int gw, int gh);
    static SIZE Cells(int size) { return { size == S ? 2 : 4, size == L ? 4 : size == T ? 6 : 2 }; }
    float Half() const { return (P(192) + P(16)) / 2; }
    float Side(int n) const { return std::round(n * Half()) - P(16); }
    void Squeeze();
    // 拉边缘改大小
    int EdgeAt(POINT p, int* uid);
    void Grip(int uid, int side);
    void PlaceGrip(Card& c);
    void Reshape(Card& c);
    void SizeTo(POINT p);
    void SizeEnd();
    void Stretch(Card& c, float w, float h);
    vector<logic::Slot> Slots();
    void Apply(const vector<logic::Slot>& v);
    void Layout(bool animate, int skip = -1);
    void Region();
    void Behind();
    void Blink(bool again);
    // 明暗：每张卡片看自己背后那一块壁纸，各定各的字色
    struct As { bool& d; bool v; As(Desk& k, const Card& c) : d(k.day_), v(k.day_) { d = c.day; } ~As() { d = v; } };
    void Sample();
    void AskMap();
    void TakeMap(vector<BYTE> m);
    void Judge(Card& c);
    void Rejudge();
    void Refill(Card& c);
    void Style();
    void MakeVisual(Card& c);
    void Glaze(Card& c);
    void Tools(Card& c);
    void Jiggle(Card& c);
    // 内容
    void Fill(int uid);
    void Fill(Card& c);
    void FillClock(Card&); void FillCalendar(Card&); void FillBox(Card&); void FillMusic(Card&);
    void FillPerf(Card&); void FillTodo(Card&); void FillFocus(Card&); void FillCount(Card&);
    void PerfUpdate(bool first);
    void Seconds();
    // 收纳盒
    void Scan(bool initial = false);
    void LoadIcons();
    void Flow(Card& c, bool animate);
    void Scroll(Card& c, float to);
    int CellAt(Card& c, POINT p);
    void FillBoxes(int id);
    void Open(Card& c);
    void ClosePopup();
    void LiftIcon(Card& c, int cell, POINT p);
    void LiftTo(POINT p);
    void LiftEnd(POINT p, bool drop);
    void MoveItems(const vector<wstring>& paths, int to, int at = INT_MAX);
    void Drop(HDROP d);
    // 操作
    void Do(const Zone& z, POINT p);
    void Menu(Card& c, int cell, POINT p);
    void AskTodo();
    void AskName(int id, POINT at);
    void FocusDone();
    void UpdateFocus();
    void DragTo(POINT p);
    void Ghost(bool on, float x = 0, float y = 0, float w = 0, float h = 0);
    void Wave();
    void WaveInk();
    void SetVisible(bool on);
    void Changed() { if (onChanged) onChanged(); }
    Card* At(int uid) { for (auto& c : cards_) if (c.uid == uid) return &c; return nullptr; }
    Card* Hit(POINT p);
    int ZoneAt(Card* c, POINT p);

    float P(float v) const { return std::round(v * k_); }
    uint32_t Ink(int a = 255) const { return (uint32_t)std::min(255, a + (a < 255) * 22) << 24 | (day_ ? 0x14171Cu : 0xFFFFFFu); }
    uint32_t Accent() const { return kAccents[g_cfg.style.accent]; }
    uint32_t AccentInk() const {                 // 强调色写成字时：深底提亮、浅底压深，不然糊在玻璃上
        uint32_t c = Accent(), o = 0xFF000000;
        for (int s = 0; s < 24; s += 8) { int v = (c >> s) & 255; o |= (uint32_t)(day_ ? v * 68 / 100 : v + (255 - v) * 55 / 100) << s; }
        return o;
    }
    wuc::SpriteVisual Put(wuc::ContainerVisual const& to, const Bitmap32& b, float x, float y);
    // align：0 左 1 中 2 右；y 是文字的垂直中线。画完后 textW_ 是文字宽度
    wuc::SpriteVisual Text(wuc::ContainerVisual const& to, const wstring& t, float px, int weight, uint32_t argb, float x, float y, int align = 0, float maxW = 400, const wchar_t* font = nullptr);
    void Icon(Card& c, int id, const wchar_t* glyph, float cx, float cy, float size, float box, uint32_t color);
    void Plate(Card& c, int id, float x, float y, float w, float h, float r);
    void Bar(wuc::ContainerVisual const& to, float x, float y, float w, float h, uint32_t col, wuc::SpriteVisual* fill);
    wuc::CompositionEllipseGeometry Ring(Card& c, float cx, float cy, float r, float thick, uint32_t col);

    MonitorInfo mon_;
    Look look_;
    int W_ = 0, H_ = 0, cols_ = 1, rows_ = 1;
    float k_ = 1, dockTop_ = 0, x0_ = 0, y0_ = 0, textW_ = 0;
    HWND visual_{}, input_{}, menuOwner_{};
    bool passThrough_ = false;
    bool visible_ = true, tracking_ = false, day_ = false, edit_ = false, remote_ = false, watched_ = false, waveDay_ = false, alive_ = false;
    int edge_ = 0, beat_ = 0;
    bool secondsRunning_ = false;
    bool inkPending_ = false;
    vector<BYTE> map_; float line_[48]; ULONGLONG askedAt_ = 0; DWORD wait_ = 0;      // 壁纸的明暗小图；屏幕边上两条线上次的样子
    wuc::Desktop::DesktopWindowTarget target_{ nullptr };
    wuc::ContainerVisual all_{ nullptr }, layer_{ nullptr }, top_{ nullptr }, scene_{ nullptr }, wave_{ nullptr }, dying_{ nullptr };
    wuc::CompositionPropertySet light_{ nullptr };
    wuc::CompositionEasingFunction ease_{ nullptr };
    wuc::CompositionBrush rim_{ nullptr }, rimMask_{ nullptr }, shade_{ nullptr };
    float spread_ = 0;
    wuc::SpriteVisual ghost_{ nullptr };
    Thumb wall_; HWND wallWin_{}; RECT wallRc_{};
    std::list<Card> cards_;
    vector<Zone> zones_;
    int hot_ = -1, hotCell_ = -1, hotCard_ = -1;
    // 按下、拖动卡片
    int press_ = -1, pressZoneId_ = 0, pressCell_ = -1; bool drag_ = false, held_ = false; POINT p0_{}; float dx_ = 0, dy_ = 0, lastX_ = 0;
    wstring pressPath_;
    vector<logic::Slot> base_;
    struct { int side = 0; POINT p{}; float x = 0, y = 0, w = 0, h = 0; logic::Slot s{}, now{}; } pull_;       // side：1 左 2 右 4 上 8 下
    wuc::SpriteVisual grip_{ nullptr }; int gripUid_ = -1, gripSide_ = 0;
    ULONGLONG clickAt_ = 0; int clickBox_ = -1;
    // 拖动图标
    struct { bool on = false; wstring path; int from = -1, over = -1, slot = 0, gx = -1, gy = -1; wuc::ContainerVisual v{ nullptr }; POINT p{}; } lift_;
    // 收纳盒
    std::map<wstring, File, PathLess> files_; int gen_ = 0; struct Eye { HANDLE h, wait = nullptr; }; vector<Eye> eyes_;
    // 消息只发通知，图像由当前桌面持有。销毁和切屏时未处理的数据跟随对象释放。
    std::mutex imageLock_;
    vector<std::pair<wstring, Bitmap32>> readyIcons_;
    vector<BYTE> readyMap_;
    bool iconsBusy_ = false, mapBusy_ = false;
    std::jthread iconWorker_, mapWorker_;
    // 各组件的状态
    int calShift_ = 0;
    MediaInfo media_; wuc::SpriteVisual tNow_{ nullptr }, tLeft_{ nullptr }; RECT seek_{}; wstring sNow_, sLeft_;
    PerfNow perf_;
    wuc::SpriteVisual perfText_[8]{ nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr }, perfFill_[3]{ nullptr, nullptr, nullptr }; wstring perfOld_[8];
    wuc::CompositionEllipseGeometry perfRing_[4]{ nullptr, nullptr, nullptr, nullptr };
    int todoTop_ = 0;
    logic::FocusSession focus_;
    wuc::SpriteVisual focusText_{ nullptr }; wstring sFocus_;
    vector<wuc::SpriteVisual> bars_; float barNow_[Spectrum::N]{}; bool waving_ = false;
};
