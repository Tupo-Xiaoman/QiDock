// 纯逻辑：不依赖窗口，方便单独测试。
#pragma once
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <vector>

namespace logic {

constexpr float kPi = 3.14159265358979f;
// 显卡统计在睡眠、驱动重置或设备切换时可能读不到。-1 表示样本缺失，下次先重建基线。
inline float EngineLoad(long long& last, long long current, double elapsed) {
    auto previous = last;
    last = current;
    if (previous < 0 || current < previous || elapsed <= 0) return 0.f;
    return (float)std::min(1., (current - previous) / elapsed);
}

struct NetworkTotals { unsigned long long down = 0, up = 0; };
inline void AddTraffic(NetworkTotals& sum, NetworkTotals old, NetworkTotals now) {
    if (now.down >= old.down) sum.down += now.down - old.down;
    if (now.up >= old.up) sum.up += now.up - old.up;
}
constexpr float kAmp = 0.62f;     // 鼠标正下方的图标放大 62%

// 放大后的位移。鼠标所在的点位移恒为 0，所以光标下的图标不会“跑掉”，
// 命中测试也可以直接用未放大的坐标。界面上由显卡侧的表达式计算同一个公式。
inline float Spread(float d, float r) {
    d = std::clamp(d, -r, r);
    return d * 0.5f + r / (2 * kPi) * std::sin(kPi * d / r);
}
inline float Magnified(float x, float mouse, float r, float mag) {
    return x + mag * kAmp * Spread(x - mouse, r);
}
inline float ScaleAt(float x, float mouse, float r, float mag) {
    float d = std::clamp(x - mouse, -r, r);
    return 1 + mag * kAmp * (1 + std::cos(kPi * d / r)) / 2;
}

struct Screen {
    std::wstring id;          // 显示器型号标识，来自 EDID
    bool internal = false;    // 笔记本自带屏幕
    bool primary = false;
    bool isVirtual = false;   // 远程控制软件造出来的虚拟屏
};

// Dock 放在哪块屏上：认识的大屏 > 笔记本屏 > 系统主屏。
// 陌生的投影仪和虚拟屏不会把 Dock 抢走。
inline int PickDockScreen(const std::vector<Screen>& s, const std::vector<std::wstring>& homes) {
    for (size_t i = 0; i < s.size(); i++)
        if (!s[i].internal && !s[i].isVirtual && std::find(homes.begin(), homes.end(), s[i].id) != homes.end()) return (int)i;
    for (size_t i = 0; i < s.size(); i++) if (s[i].internal) return (int)i;
    for (size_t i = 0; i < s.size(); i++) if (s[i].primary) return (int)i;
    return s.empty() ? -1 : 0;
}

// 屏幕组合的唯一名字，用来分别记住“宿舍”和“外出”的窗口位置。
inline std::wstring SceneKey(const std::vector<Screen>& s) {
    std::vector<std::wstring> ids;
    for (auto& x : s) ids.push_back(x.id);
    std::sort(ids.begin(), ids.end());
    std::wstring k;
    for (auto& i : ids) k += i + L"|";
    return k;
}

inline std::wstring Lower(std::wstring s) {
    for (auto& c : s) if (c >= L'A' && c <= L'Z') c += 32;
    return s;
}

// 固定的快捷方式和实际运行的程序是否同一个软件。
// 有些软件的主程序装在快捷方式所指目录的子目录里（按版本号分目录）。
inline bool SameApp(const std::wstring& a, const std::wstring& b) {
    if (a == b) return true;
    auto pa = a.rfind(L'\\'), pb = b.rfind(L'\\');
    if (pa == std::wstring::npos || pb == std::wstring::npos) return false;
    if (a.substr(pa) != b.substr(pb)) return false;
    auto da = a.substr(0, pa + 1), db = b.substr(0, pb + 1);
    if (da.size() < 8 || db.size() < 8) return false;
    return da.rfind(db, 0) == 0 || db.rfind(da, 0) == 0;
}

struct PreviewPage {
    static constexpr int capacity = 8;
    int index, pages, start, count;
};
inline PreviewPage Preview(int windows, int requested) {
    constexpr int n = PreviewPage::capacity;
    if (windows <= 0) return {};
    int pages = 1 + (windows - 1) / n;
    int index = std::clamp(requested, 0, pages - 1);
    return { index, pages, index * n, std::min(n, windows - index * n) };
}

// 先分配序号，再提交异步读取；较早的封面即使最后返回也不能盖掉新歌。
struct MediaRequests {
    unsigned long long latest = 0;
    bool closed = false;
    unsigned long long Begin() { return ++latest; }
    bool Accept(unsigned long long id) const { return !closed && id == latest; }
};

// 专注跟着同一次运行中的任务走，显示器或外观变化只重建显示层。
struct FocusSession {
    using Tick = unsigned long long;
    Tick end = 0;
    unsigned remaining = 0;
    std::wstring title;
    void Reset(int minutes) { end = 0; remaining = minutes * 60000u; title.clear(); }
    bool Running() const { return end != 0; }
    bool Idle(int minutes) const { return !Running() && remaining == minutes * 60000u && title.empty(); }
    unsigned Left(Tick now) const { return !Running() ? remaining : end > now ? (unsigned)(end - now) : 0; }
    void Start(Tick now) { if (!Running() && remaining) end = now + remaining; }
    void Pause(Tick now) { remaining = Left(now); end = 0; }
    bool StartTask(const std::wstring& name, int minutes, Tick now) {
        if (!Idle(minutes) || name.empty()) return false;
        title = name; Start(now); return true;
    }
};

// ---- 日期 ----
inline int DayNumber(int y, int m, int d) {            // 从固定起点数过来的天数，用来算“还有几天”
    y -= m <= 2;
    int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy;
}
inline int Weekday(int y, int m, int d) { return (DayNumber(y, m, d) + 3) % 7; }   // 0 = 周日
inline int MonthDays(int y, int m) {
    return m == 2 ? 28 + ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) : 30 + ((m + (m > 7)) & 1);
}
// 2024–2060 年：正月初一是几月几号、第几个月是闰月（0 = 没有）、每个月是否 30 天
struct LunarYear { int m, d, leap; unsigned big; };
inline constexpr int kLunarFrom = 2024;
inline constexpr LunarYear kLunar[] = { { 2, 10, 0, 0x6D2 }, { 1, 29, 7, 0xEA5 }, { 2, 17, 0, 0x725 }, { 2, 6, 0, 0x64B }, { 1, 26, 6, 0xC97 }, { 2, 13, 0, 0xCAB }, { 2, 3, 0, 0x55A }, { 1, 23, 4, 0xAD6 }, { 2, 11, 0, 0xB69 }, { 1, 31, 12, 0x1752 }, { 2, 19, 0, 0xB52 }, { 2, 8, 0, 0xB25 }, { 1, 28, 7, 0x1A4B }, { 2, 15, 0, 0xA4B }, { 2, 4, 0, 0x4AB }, { 1, 24, 6, 0x55B }, { 2, 12, 0, 0x5AD }, { 2, 1, 0, 0xB6A }, { 1, 22, 3, 0x1B52 }, { 2, 10, 0, 0xD92 }, { 1, 30, 8, 0x1D25 }, { 2, 17, 0, 0xD25 }, { 2, 6, 0, 0xA55 }, { 1, 26, 6, 0x14AD }, { 2, 14, 0, 0x4B6 }, { 2, 2, 0, 0x5B5 }, { 1, 23, 4, 0xDAA }, { 2, 11, 0, 0xEC9 }, { 2, 1, 9, 0x1E92 }, { 2, 19, 0, 0xE92 }, { 2, 8, 0, 0xD26 }, { 1, 28, 7, 0xA56 }, { 2, 15, 0, 0xA57 }, { 2, 4, 0, 0x4D6 }, { 1, 24, 5, 0x6D5 }, { 2, 12, 0, 0x755 }, { 2, 2, 0, 0x749 } };
struct LunarDate { int month = 0, day = 0; bool leap = false; int index = 0; };   // index 是这一年的第几个月，闰月也算
inline LunarDate Lunar(int y, int m, int d) {
    int n = DayNumber(y, m, d), i = y - kLunarFrom, cnt = (int)(sizeof kLunar / sizeof *kLunar);
    if (i >= 0 && i < cnt && n < DayNumber(y, kLunar[i].m, kLunar[i].d)) i--;
    if (i < 0 || i >= cnt) return {};
    auto& L = kLunar[i];
    n -= DayNumber(kLunarFrom + i, L.m, L.d);
    for (int k = 1; k <= 13; k++) {
        int len = 29 + ((L.big >> (k - 1)) & 1);
        if (n < len) return { L.leap && k >= L.leap ? k - 1 : k, n + 1, L.leap == k, k };
        n -= len;
    }
    return {};
}
inline std::wstring LunarText(LunarDate l) {
    if (!l.month) return L"";
    static const wchar_t* M[] = { L"正", L"二", L"三", L"四", L"五", L"六", L"七", L"八", L"九", L"十", L"冬", L"腊" };
    static const wchar_t* N[] = { L"一", L"二", L"三", L"四", L"五", L"六", L"七", L"八", L"九", L"十" };
    std::wstring t = (l.leap ? L"闰" : L"") + std::wstring(M[l.month - 1]) + L"月";
    int d = l.day;
    if (d == 10) return t + L"初十";
    if (d == 20) return t + L"二十";
    if (d == 30) return t + L"三十";
    return t + (d < 10 ? L"初" : d < 20 ? L"十" : L"廿") + N[(d - 1) % 10];
}

// ---- 桌面收纳：按名字给图标分类 ----
enum Box { Create, Ai, Code, Study, Media, Tools, Docs, BoxCount };
inline constexpr const wchar_t* kBoxNames[] = { L"创作", L"AI", L"开发", L"学习", L"影音", L"工具", L"文件" };
inline int BoxOf(const std::wstring& name, const std::wstring& ext, bool folder) {
    if (folder || (ext != L".lnk" && ext != L".url" && ext != L".exe")) return Docs;
    std::wstring n = Lower(name);
    auto any = [&](std::initializer_list<const wchar_t*> k) { for (auto x : k) if (n.find(x) != std::wstring::npos) return true; return false; };
    if (any({ L"photoshop", L"adobe", L"illustrator", L"premiere", L"after effects", L"audition", L"lightroom", L"davinci", L"blender", L"剪映", L"world machine", L"worldpainter",
              L"blockbench", L"cinema 4d", L"figma", L"open design", L"建筑学长", L"houdini", L"substance", L"zbrush", L"pixpin", L"obs" }) && !any({ L"obsidian" })) return Create;
    if (any({ L"codex" })) return Ai;   // 先排除被 code 子串误命中的情况
    if (any({ L"trae", L"qoder", L"visual studio", L"code", L"devin", L"godot", L"unreal", L"unity", L"tuanjie", L"开发者", L"antigravity", L"cursor", L"github", L"git", L"docker",
              L"terminal", L"pycharm", L"idea", L"windsurf", L"epic games", L"orca", L"cc switch" })) return Code;
    if (any({ L"gemini", L"kimi", L"豆包", L"cherry", L"libtv", L"即梦", L"kling", L"minimax", L"comfy", L"wan 2", L"grok", L"deepseek", L"chatgpt", L"claude", L"通义", L"元宝",
              L"workbuddy", L"xiaoman", L"ollama", L"lm studio", L"hermes", L"midjourney" })) return Ai;
    if (any({ L"word", L"excel", L"powerpoint", L"access", L"publisher", L"onenote", L"outlook", L"wps", L"飞书", L"腾讯会议", L"xmind", L"obsidian", L"不背单词", L"印象笔记", L"钉钉", L"notion", L"ocs", L"zotero", L"学习" })) return Study;
    if (any({ L"微信", L"qq", L"哔哩", L"bilibili", L"抖音", L"音乐", L"网易云", L"kook", L"oopz", L"爱发电", L"直播", L"steam", L"播放器", L"wallpaper", L"plain craft", L"minecraft", L"discord", L"spotify", L"游戏" })) return Media;
    return Tools;
}

// ---- 桌面网格：卡片占几格、放哪一格 ----
struct Slot { int id, x, y, w, h; };          // x < 0 表示这块屏上放不下，先不显示
inline bool Overlap(const Slot& a, const Slot& b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
inline bool Fits(const std::vector<Slot>& v, const Slot& s, int cols, int rows) {
    if (s.x < 0 || s.y < 0 || s.x + s.w > cols || s.y + s.h > rows) return false;
    for (auto& o : v) if (o.id != s.id && o.x >= 0 && Overlap(o, s)) return false;
    return true;
}
inline bool Nearest(const std::vector<Slot>& v, Slot& s, int cols, int rows) {      // 找离它最近的空位
    int best = 1 << 30, bx = -1, by = -1;
    for (int y = 0; y + s.h <= rows; y++) for (int x = 0; x + s.w <= cols; x++) {
        Slot t{ s.id, x, y, s.w, s.h };
        int d = (x - s.x) * (x - s.x) + (y - s.y) * (y - s.y) + (y < s.y);          // 一样近时优先往下
        if (d < best && Fits(v, t, cols, rows)) { best = d; bx = x; by = y; }
    }
    s.x = bx; s.y = by;
    return bx >= 0;
}
// 把 m 放到它想去的格子，被压住的卡片各自挪到最近的空位，其他一律不动
inline std::vector<Slot> Arrange(std::vector<Slot> v, Slot m, int cols, int rows) {
    m.x = std::clamp(m.x, 0, std::max(0, cols - m.w)); m.y = std::clamp(m.y, 0, std::max(0, rows - m.h));
    std::vector<Slot> out, hit;
    for (auto& o : v) if (o.id != m.id) (o.x >= 0 && !Overlap(o, m) ? out : hit).push_back(o);
    out.push_back(m);
    std::stable_sort(hit.begin(), hit.end(), [](auto& a, auto& b) { return a.w * a.h > b.w * b.h; });
    for (auto& o : hit) { if (o.x < 0) o.x = o.y = 0; Nearest(out, o, cols, rows); out.push_back(o); }
    return out;
}
// 摆完以后，原来看得见的卡片有没有被挤没
inline bool Lost(const std::vector<Slot>& before, const std::vector<Slot>& after) {
    for (auto& a : after) if (a.x < 0) for (auto& b : before) if (b.id == a.id && b.x >= 0) return true;
    return false;
}
// 收纳盒这么大时，里面一行放几个、放几行
inline int BoxCols(float w) { return std::max(1, (int)((w - 30) / 74 + .02f)); }
inline int BoxRows(float h) { return std::max(1, (int)std::round((h - 49) / 74)); }
// 旧版的摆法是整格（12|编号,x,y;…），现在是半格并且带大小（24h|编号,x,y,宽,高;…）
template <class SizeOf> std::wstring Halve(const std::wstring& t, SizeOf size) {
    if (t.find(L'h') != std::wstring::npos) return t;
    std::wstring o = std::to_wstring(_wtoi(t.c_str()) * 2) + L"h|";
    for (size_t p = t.find(L'|'); p != std::wstring::npos; p = t.find(L';', p + 1)) {
        int u, x, y;
        if (swscanf_s(t.c_str() + p + 1, L"%d,%d,%d", &u, &x, &y) != 3) continue;
        auto [w, h] = size(u);
        if (o.back() != L'|') o += L';';
        for (int v : { u, x * 2, y * 2, w }) o += std::to_wstring(v) + L",";
        o += std::to_wstring(h);
    }
    return o;
}
// 换到另一块屏：左边的仍靠左，右边的仍靠右，挤不下的找最近的空位
inline std::vector<Slot> Refit(const std::vector<Slot>& v, int from, int cols, int rows) {
    std::vector<Slot> out, wait;
    for (auto o : v) {
        if (from != cols && o.x >= 0 && 2 * o.x + o.w > from) o.x += cols - from;
        (Fits(out, o, cols, rows) ? out : wait).push_back(o);
    }
    for (auto& o : wait) { if (o.x < 0) o.x = o.y = 0; Nearest(out, o, cols, rows); out.push_back(o); }
    return out;
}

}
