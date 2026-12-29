#include "panels.h"
#include "island.h"
#include <commctrl.h>
#include <shlobj.h>
#include <atomic>
#include <chrono>
#include <thread>
#include <initguid.h>
#include <oleacc.h>

namespace {
using std::to_wstring;
enum { Query = 10, System, Close, Prev, Next, Home, AllApps, Today, Dates, Volume, Mute,
       MusicPrev, MusicPlay, MusicNext, Settings, Filter = 30, Link = 40, Pin = 60, Result = 80 };
constexpr UINT Redraw = WM_APP + 100, Action = WM_APP + 101, Hide = WM_APP + 102;
constexpr int PageSize = 6;
constexpr const wchar_t* Symbol = L"Segoe Fluent Icons";
constexpr const wchar_t* Prompt = L"搜索应用、桌面文件和设置";
struct LinkInfo { const wchar_t *name, *uri, *glyph; };
constexpr LinkInfo links[] = {
    { L"Wi-Fi", L"ms-settings:network-wifi", L"\xE701" }, { L"蓝牙", L"ms-settings:bluetooth", L"\xE702" },
    { L"显示", L"ms-settings:display", L"\xE7F4" }, { L"声音", L"ms-settings:sound", L"\xE767" },
    { L"电源和电池", L"ms-settings:powersleep", L"\xEBA7" }, { L"通知", L"ms-settings:notifications", L"\xE91C" },
    { L"个性化", L"ms-settings:personalization", L"\xE771" }, { L"日期和时间", L"ms-settings:dateandtime", L"\xE823" },
    { L"Windows 更新", L"ms-settings:windowsupdate", L"\xE895" }, { L"Windows 设置", L"ms-settings:", L"\xE713" }
};
constexpr LinkInfo places[] = {
    { L"文件资源管理器", L"", L"\xE8B7" }, { L"下载", L"shell:Downloads", L"\xE896" },
    { L"文档", L"shell:Personal", L"\xE8A5" }, { L"设置", L"ms-settings:", L"\xE713" }
};
AppInfo Destination(const LinkInfo& l) {
    AppInfo a; a.name = l.name;
    if (wstring(l.uri).starts_with(L"ms-settings:")) a.exe = l.uri;
    else { a.exe = L"explorer.exe"; a.args = l.uri; }
    return a;
}

// Shell 枚举可能需要几秒。后台只写一次，主线程看到 ready 后再读取，不跨线程传递 COM 指针或窗口句柄。
struct Catalog {
    vector<AppInfo> apps;
    std::atomic_bool ready = false;
    ULONGLONG since = GetTickCount64();
    void Read() {
        winrt::com_ptr<IShellItem> folder, item;
        winrt::com_ptr<IEnumShellItems> seq;
        if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(folder.put()))) ||
            FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(seq.put())))) return;
        while (seq->Next(1, item.put(), nullptr) == S_OK) {
            auto get = [&](SIGDN f) {
                PWSTR p = nullptr;
                if (FAILED(item->GetDisplayName(f, &p)) || !p) return wstring{};
                wstring s(p); CoTaskMemFree(p); return s;
            };
            AppInfo a; a.name = get(SIGDN_NORMALDISPLAY); a.aumid = get(SIGDN_PARENTRELATIVEPARSING);
            if (!a.name.empty() && !a.aumid.empty()) {
                a.key = logic::Lower(a.aumid);
                apps.push_back(std::move(a));
            }
            item = nullptr;
        }
        std::stable_sort(apps.begin(), apps.end(), [](auto& a, auto& b) { return PathLess{}(a.name, b.name); });
    }
};
struct Entry { AppInfo app; int group; wstring match; };
constexpr const wchar_t* groups[] = { L"全部", L"应用", L"桌面", L"设置" };
constexpr const wchar_t* titles[] = { L"开始", L"搜索", L"快捷设置", L"日历" };
constexpr const wchar_t* originals[] = { L"原生开始", L"Windows 搜索", L"原生快捷设置", L"通知中心" };
}

struct Panels::View {
    Native native;
    Open open;
    HWND h{}, edit{};
    HFONT font{};
    HBRUSH field{};
    winrt::com_ptr<IAccPropServices> accessible;
    wuc::Desktop::DesktopWindowTarget target{ nullptr };
    wuc::ContainerVisual root{ nullptr }, body{ nullptr };
    PanelKind kind{};
    float scale = 1;
    int width{}, height{}, hot{}, selected{}, filter{}, month{}, page{};
    bool dark{}, pending{}, composing{}, building{}, all{}, catalogAdded{};
    uint32_t ink{}, sub{}, accent{}, tile{};
    std::map<int, HWND> controls;
    std::map<int, wuc::SpriteVisual> highlights;
    std::map<int, Bitmap32> icons;
    std::shared_ptr<Catalog> catalog;
    vector<Entry> entries;
    vector<int> results;
    vector<AppInfo> pins;
    wstring query;

    View(Native n, Open o) : native(std::move(n)), open(std::move(o)) {}
    ~View() { Reset(); }
    int P(int n) const { return (int)std::lround(n * scale); }
    bool Visible() const { return h && IsWindowVisible(h); }
    bool Launcher() const { return kind == PanelKind::Start || kind == PanelKind::Search; }
    bool Grid() const { return kind == PanelKind::Start && query.empty() && !all; }
    bool Loading() const { return catalog && !catalogAdded; }
    void Conceal() {
        // UIA 写入后，活动窗口有时是分层输入框。先交回父窗口再隐藏，避免留下活动的隐藏子窗口。
        if (IsChild(h, GetActiveWindow())) SetActiveWindow(h);
        ShowWindow(h, SW_HIDE);
    }
    void Reset() {
        if (!h) return;
        building = true;
        Conceal();
        if (accessible) {
            accessible->ClearHwndProps(edit, (DWORD)OBJID_CLIENT, CHILDID_SELF, &PROPID_ACC_NAME, 1);
            accessible = nullptr;
        }
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        if (target) { target.Root(nullptr); target.Close(); target = nullptr; }
        DestroyWindow(h);
        if (font) DeleteObject(font);
        if (field) DeleteObject(field);
        h = edit = nullptr; font = nullptr; field = nullptr; root = body = nullptr;
        controls.clear(); highlights.clear(); icons.clear(); entries.clear(); results.clear(); pins.clear(); query.clear();
        hot = selected = filter = month = page = 0;
        pending = composing = building = all = catalogAdded = false;
    }
    void Later() {
        if (!pending && !building && h) pending = !!PostMessageW(h, Redraw, 0, 0);
    }
    void Add(const AppInfo& a, int group) {
        if (a.name.empty() || (a.exe.empty() && a.aumid.empty())) return;
        wstring s = logic::Lower(a.name);
        if (group == 2) s += L" " + logic::Lower(a.exe.substr(a.exe.rfind(L'\\') + 1));
        entries.push_back({ a, group, std::move(s) });
    }
    void Index(const vector<AppInfo>& desktop) {
        pins = g_cfg.pins;
        for (auto& a : pins) {
            if (a.name.empty()) a.name = a.exe.empty() ? a.aumid : a.exe.substr(a.exe.rfind(L'\\') + 1);
            Add(a, 1);
        }
        for (auto& a : desktop) Add(a, 2);
        for (auto& link : links) Add(Destination(link), 3);
        if (!catalog || (catalog->ready && GetTickCount64() - catalog->since > 60000)) {
            catalog = std::make_shared<Catalog>();
            try {
                std::thread([c = catalog] {
                    if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
                        try { c->Read(); } catch (...) { c->apps.clear(); }
                        CoUninitialize();
                    }
                    c->ready = true;
                }).detach();
            } catch (...) { catalog->ready = true; }
        }
        if (catalog->ready) Merge();
        else SetTimer(h, 1, 130, nullptr);
        Match();
    }
    void Merge() {
        if (!Loading() || !catalog->ready) return;
        KillTimer(h, 1);
        catalogAdded = true;
        std::set<wstring, PathLess> names;
        for (auto& a : pins) names.insert(a.name);
        for (auto& a : catalog->apps) if (!names.count(a.name)) Add(a, 1);
    }
    void Match() {
        results.clear();
        vector<int> prefix, partial;
        for (int i = 0; i < (int)entries.size(); ++i) {
            auto& e = entries[i];
            if (filter && filter != e.group) continue;
            auto pos = e.match.find(query);
            if (pos == wstring::npos) continue;
            if (query.empty() || logic::Lower(e.app.name) == query) results.push_back(i);
            else (pos ? partial : prefix).push_back(i);
        }
        results.insert(results.end(), prefix.begin(), prefix.end());
        results.insert(results.end(), partial.begin(), partial.end());
        selected = page = 0;
    }
    void Highlight() {
        if (building) return;
        HWND focus = GetFocus();
        for (auto& [id, v] : highlights) {
            bool key = focus == controls.at(id);
            bool choice = focus == edit && id == Result + selected % PageSize;
            v.Opacity(key ? 1.f : hot == id ? .77f : choice ? .48f : 0.f);
        }
    }
    wuc::SpriteVisual Image(const Bitmap32& b, int x, int y) {
        auto v = g_gfx.comp.CreateSpriteVisual();
        v.Brush(g_gfx.Brush(b));
        v.Size({ (float)b.w, (float)b.h });
        v.Offset({ (float)x, (float)y, 0 });
        body.Children().InsertAtTop(v);
        return v;
    }
    void Text(const wstring& t, int x, int Y, int w, int size, uint32_t col, int weight = FW_NORMAL, bool center = false, const wchar_t* face = L"Microsoft YaHei UI") {
        if (t.empty()) return;
        auto b = MakeText(t, size * scale, weight, col, P(w), face);
        Image(b, P(x) + (center ? (P(w) - b.w) / 2 : 0), P(Y) - b.h / 2);
    }
    void Glyph(const wchar_t* t, int x, int y, int size, uint32_t col) {
        Text(t, x - size, y, 2 * size, size, col, FW_NORMAL, true, Symbol);
    }
    wuc::SpriteVisual Rect(int x, int y, int w, int ht, int r, uint32_t col) {
        return Image(MakeRound(P(w), P(ht), r * scale, col), P(x), P(y));
    }
    // 真实的子控件提供可访问名称、Tab 焦点、键盘和 Invoke。仅将绘制交给玻璃合成层。
    HWND Control(int id, const wstring& name, int x, int y, int w, int ht, const wchar_t* cls = L"BUTTON") {
        auto& b = controls[id];
        if (!b) {
            DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
            if (id == Query) style |= ES_AUTOHSCROLL;
            else if (id == Volume) style |= TBS_NOTICKS | TBS_HORZ;
            else style |= BS_PUSHBUTTON | BS_NOTIFY;
            b = CreateWindowExW(id == Query ? WS_EX_LAYERED : WS_EX_NOREDIRECTIONBITMAP, cls, name.c_str(), style, P(x), P(y), P(w), P(ht),
                h, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
            if (!b || !SetWindowSubclass(b, Child, id, (DWORD_PTR)this)) throw winrt::hresult_error(E_FAIL);
        } else {
            SetWindowTextW(b, name.c_str());
            SetWindowPos(b, nullptr, P(x), P(y), P(w), P(ht), SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
        }
        return b;
    }
    void Button(int id, const wstring& title, int x, int y, int w, int ht, bool label = true, uint32_t bg = 0) {
        Control(id, title, x, y, w, ht);
        int r = std::min(14, ht / 2);
        if (bg) Rect(x, y, w, ht, r, bg);
        auto glow = Rect(x, y, w, ht, r, dark ? 0x5088BDFF : 0x462779F5);
        glow.Opacity(0);
        highlights.emplace(id, glow);
        if (label) Text(title, x, y + ht / 2, w - 1, 13, ink, FW_MEDIUM, true);
    }
    void SymbolButton(int id, const wchar_t* name, const wchar_t* glyph, int x, int y) {
        Button(id, name, x, y, 34, 34, false, tile);
        Glyph(glyph, x + 17, y + 17, 14, ink);
    }

    void LaunchPage() {
        Rect(22, 68, width - 44, 44, 22, dark ? 0xFF24272E : 0xFFFAFBFD);
        Glyph(L"\xE721", 46, 90, 17, accent);
        if (Grid()) {
            Text(L"固定应用", 28, 148, 200, 16, ink, FW_SEMIBOLD);
            Button(AllApps, L"全部应用", width - 122, 131, 100, 34, false, tile);
            Text(L"全部应用", width - 106, 148, 60, 13, ink);
            Glyph(L"\xE76C", width - 40, 148, 11, ink);
            for (int k = 0; k < 6 && k < (int)pins.size(); ++k) {
                int x = 22 + (k % 3) * 158, y = 180 + (k / 3) * 103;
                Button(Pin + k, pins[k].name, x, y, 148, 93, false, tile);
                auto& b = icons[k];
                if (b.px.empty()) { Item it; it.app = pins[k]; b = MakeIcon(it, P(40)); }
                Image(b, P(x + 74) - b.w / 2, P(y + 34) - b.h / 2);
                Text(pins[k].name, x + 7, y + 73, 134, 13, ink, FW_MEDIUM, true);
            }
            if (pins.empty()) Text(L"右键 Dock 上的应用即可固定", 22, 255, 464, 15, sub, FW_NORMAL, true);
            Text(L"常用位置", 28, 411, 200, 16, ink, FW_SEMIBOLD);
            for (int k = 0; k < 4; ++k) {
                auto& item = places[k];
                int x = 22 + k * 118;
                Button(Link + k, item.name, x, 441, 110, 79, false, tile);
                Glyph(item.glyph, x + 55, 466, 22, accent);
                Text(item.name, x, 498, 110, 13, ink, FW_NORMAL, true);
            }
            return;
        }
        for (int k = 0; k < 4; ++k) Button(Filter + k, groups[k], 22 + k * 77, 129, 70, 32, true,
            filter == k ? (dark ? 0x707BB8FD : 0x603782F6) : tile);
        if (kind == PanelKind::Start) Button(Home, L"返回开始", width - 117, 129, 95, 32, true, tile);
        int n = (int)results.size();
        for (int k = 0; k < PageSize && page * PageSize + k < n; ++k) {
            auto& e = entries[results[page * PageSize + k]];
            int y = 174 + 50 * k;
            Button(Result + k, e.app.name, 22, y, 464, 48, false);
            Rect(31, y + 7, 34, 34, 10, tile);
            Glyph(e.group == 1 ? L"\xE71D" : e.group == 2 ? L"\xE8A5" : L"\xE713", 48, y + 24, 17, accent);
            Text(e.app.name, 78, y + 24, 331, 15, ink, FW_MEDIUM);
            Text(groups[e.group], 417, y + 24, 60, 12, sub, FW_NORMAL, true);
        }
        if (!n) {
            Glyph(L"\xE721", width / 2, 278, 26, sub);
            Text(Loading() ? L"正在读取已安装的应用…" : L"没有匹配项", 22, 321, 464, 17, ink, FW_SEMIBOLD, true);
            if (!Loading()) Text(L"可通过右上角的原生入口搜索更多内容", 22, 355, 464, 13, sub, FW_NORMAL, true);
        }
        int count = (n + PageSize - 1) / PageSize;
        wstring status = to_wstring(n) + L" 项";
        if (Loading()) status += L"   ·   正在载入应用";
        else if (count > 1) status += L"   ·   第 " + to_wstring(page + 1) + L" / " + to_wstring(count) + L" 页";
        Text(status, 30, 503, 300, 13, sub);
        if (page) SymbolButton(Prev, L"上一页", L"\xE76B", 410, 486);
        if (page + 1 < count) SymbolButton(Next, L"下一页", L"\xE76C", 452, 486);
    }
    void QuickPage() {
        for (int k = 0; k < 6; ++k) {
            int x = 22 + (k % 3) * 124, y = 73 + (k / 3) * 86;
            Button(Link + k, links[k].name, x, y, 114, 76, false, tile);
            Glyph(links[k].glyph, x + 57, y + 24, 21, accent);
            Glyph(L"\xE8A7", x + 98, y + 15, 10, sub);
            Text(links[k].name, x, y + 54, 114, 13, ink, FW_MEDIUM, true);
        }
        bool mute = false;
        int val = (int)std::lround(g_sound.Level(&mute) * 100);
        Rect(22, 250, 362, 60, 17, tile);
        Button(Mute, mute ? L"取消静音" : L"静音", 31, 263, 36, 34, false);
        Glyph(mute ? L"\xE74F" : L"\xE767", 49, 280, 18, ink);
        auto track = Control(Volume, L"音量", 75, 263, 244, 34, TRACKBAR_CLASSW);
        SendMessageW(track, TBM_SETPOS, FALSE, val);
        auto bg = Rect(75, 263, 244, 34, 12, 0x363289FF);
        highlights.emplace(Volume, bg);
        Rect(85, 277, 224, 6, 3, dark ? 0x40FFFFFF : 0x260C1C32);
        int fill = (val * 224 + 50) / 100;
        if (!mute && fill) Rect(85, 277, fill, 6, 3, 0xFF327FF5);
        Rect(76 + fill, 271, 18, 18, 9, mute ? 0xFF90969F : 0xFF327FF5);
        Rect(80 + fill, 275, 10, 10, 5, 0xFFFFFFFF);
        Text(to_wstring(val) + L"%", 323, 280, 55, 13, ink, FW_MEDIUM, true);
        auto media = g_sound.Media();
        if (media.has && height >= 456) {
            Rect(22, 324, 362, 60, 17, tile);
            Text(media.title, 38, 347, 202, 14, ink, FW_SEMIBOLD);
            Text(media.artist, 38, 367, 202, 12, sub);
            SymbolButton(MusicPrev, L"上一首", L"\xE892", 252, 337);
            SymbolButton(MusicPlay, media.playing ? L"暂停" : L"播放", media.playing ? L"\xE769" : L"\xE768", 294, 337);
            SymbolButton(MusicNext, L"下一首", L"\xE893", 336, 337);
        }
        int y = height - 38;
        SYSTEM_POWER_STATUS power{};
        if (GetSystemPowerStatus(&power) && power.BatteryLifePercent <= 100) {
            Glyph(L"\xEBA7", 41, y, 19, ink);
            Text(to_wstring(power.BatteryLifePercent) + L"%" + (power.ACLineStatus == 1 ? L"  ·  已接通电源" : L""), 61, y, 178, 13, ink);
        }
        Button(Settings, L"所有设置", 281, y - 17, 103, 34, true, tile);
    }
    void CalendarPage() {
        using namespace std::chrono;
        SYSTEMTIME t{}; GetLocalTime(&t);
        year_month now = year(t.wYear) / t.wMonth;
        auto ym = now + months(month);
        int first = (int)weekday(sys_days(ym / 1)).iso_encoding() - 1;
        int count = (int)(unsigned)(ym / last).day();
        Text(to_wstring((int)ym.year()) + L" 年 " + to_wstring((unsigned)ym.month()) + L" 月", 29, 97, 190, 21, ink, FW_SEMIBOLD);
        Button(Today, L"今天", 232, 80, 66, 34, true, tile);
        SymbolButton(Prev, L"上个月", L"\xE76B", 308, 80);
        SymbolButton(Next, L"下个月", L"\xE76C", 350, 80);
        Rect(22, 132, 362, 292, 20, tile);
        for (int i = 0; i < 7; ++i)
            Text(wstring(1, L"一二三四五六日"[i]), 35 + 48 * i, 157, 48, 13, sub, FW_MEDIUM, true);
        for (int i = 1; i <= count; ++i) {
            int slot = i - 1 + first, x = 35 + (slot % 7) * 48, y = 195 + (slot / 7) * 41;
            bool today = !month && t.wDay == i;
            if (today) Rect(x + 6, y - 18, 36, 36, 18, 0xFF246FE3);
            Text(to_wstring(i), x, y, 48, 15, today ? 0xFFFFFFFF : (slot % 7 >= 5 ? sub : ink), today ? FW_BOLD : FW_MEDIUM, true);
        }
        Text(L"今天  " + to_wstring(t.wMonth) + L" 月 " + to_wstring(t.wDay) + L" 日", 30, 463, 210, 14, ink, FW_MEDIUM);
        Button(Dates, L"日期和时间设置", 250, 446, 134, 34, true, tile);
    }
    void Draw() {
        building = true;
        body.Children().RemoveAll();
        highlights.clear();
        Text(titles[(int)kind], 27, 36, width - 217, 21, ink, FW_SEMIBOLD);
        Button(System, originals[(int)(Launcher() && !query.empty() ? PanelKind::Search : kind)], width - 193, 19, 128, 34, true, tile);
        SymbolButton(Close, L"关闭", L"\xE8BB", width - 56, 19);
        if (Launcher()) LaunchPage();
        else if (kind == PanelKind::Quick) QuickPage();
        else CalendarPage();
        for (auto i = controls.begin(); i != controls.end(); ) {
            if (i->first != Query && !highlights.count(i->first)) {
                if (GetFocus() == i->second) SetFocus(edit ? edit : controls.at(System));
                DestroyWindow(i->second);
                i = controls.erase(i);
            } else ++i;
        }
        building = false;
        Highlight();
    }

    void Start(HWND window, Look look, int W, int H, const vector<AppInfo>& desktop) {
        h = window;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)this);
        dark = look.dark;
        ink = dark ? 0xFFF7FAFF : 0xFF121B27;
        sub = dark ? 0xFFDFE6F0 : 0xFF334055;
        accent = dark ? 0xFF88C5FF : 0xFF0954AF;
        tile = dark ? 0x22FFFFFF : 0x60FFFFFF;
        int r = P(25);
        HRGN shape = CreateRoundRectRgn(0, 0, W + 1, H + 1, r * 2, r * 2);
        if (shape && !SetWindowRgn(h, shape, FALSE)) DeleteObject(shape);
        auto& c = g_gfx.comp;
        target = g_gfx.Target(h, false);
        root = c.CreateContainerVisual();
        root.Size({ (float)W, (float)H });
        target.Root(root);
        auto layer = [&](const wuc::CompositionBrush& b) {
            auto v = c.CreateSpriteVisual();
            v.RelativeSizeAdjustment({ 1, 1 });
            v.Brush(b);
            root.Children().InsertAtTop(v);
        };
        if (!look.solid) layer(Soften(c.CreateHostBackdropBrush(), 9 * scale, 1.2f, 1.f, 0));
        layer(c.CreateColorBrush(dark ? winrt::Windows::UI::Color{ (BYTE)(look.solid ? 255 : 153), 18, 23, 32 }
                                      : winrt::Windows::UI::Color{ (BYTE)(look.solid ? 255 : 143), 244, 249, 255 }));
        auto edge = c.CreateNineGridBrush();
        edge.Source(g_gfx.Brush(MakeRim(scale * .8f, (float)r, true)));
        edge.SetInsets((float)r);
        layer(edge);
        body = c.CreateContainerVisual();
        root.Children().InsertAtTop(body);
        if (Launcher()) {
            Index(desktop);
            edit = Control(Query, L"", 67, 78, width - 112, 25, L"EDIT");
            font = CreateFontW(-P(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
            field = CreateSolidBrush(dark ? RGB(36,39,46) : RGB(250,251,253));
            if (!SetLayeredWindowAttributes(edit, 0, 255, LWA_ALPHA)) throw winrt::hresult_error(E_FAIL);
            SendMessageW(edit, WM_SETFONT, (WPARAM)font, TRUE);
            SendMessageW(edit, EM_SETLIMITTEXT, 255, 0);
            SendMessageW(edit, EM_SETCUEBANNER, TRUE, (LPARAM)Prompt);
            if (SUCCEEDED(CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(accessible.put()))))
                accessible->SetHwndPropStr(edit, (DWORD)OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_NAME, Prompt);
        }
        Draw();
        g_gfx.Commit();
        ShowWindow(h, SW_SHOW);
        SetForegroundWindow(h);
        SetFocus(edit ? edit : controls.at(System));
    }
    void Change(int step) {
        if (kind == PanelKind::Calendar) month = std::clamp(month + step, -1200, 1200);
        else if (Launcher() && !Grid()) {
            page = std::clamp(page + step, 0, std::max(0, ((int)results.size() - 1) / PageSize));
            selected = page * PageSize;
        } else return;
        Later();
    }
    void Click(int id) {
        auto run = [&](AppInfo a) { Conceal(); open(a); };
        if (id == Close) Conceal();
        else if (id == System) {
            auto os = Launcher() && !query.empty() ? PanelKind::Search : kind;
            Conceal();
            native(os);
        }
        else if (id == Prev || id == Next) Change(id == Next ? 1 : -1);
        else if (id == Home || id == AllApps || (id >= Filter && id < Filter + 4)) {
            all = id != Home;
            filter = id == Home ? 0 : id == AllApps ? 1 : id - Filter;
            if (!all) SetWindowTextW(edit, L"");
            Match(); SetFocus(edit); Later();
        }
        else if (id >= Pin && id < Pin + (int)std::min<size_t>(6, pins.size())) run(pins[id - Pin]);
        else if (id >= Result && id < Result + PageSize) {
            int offset = page * PageSize + id - Result;
            if (!Grid() && offset < (int)results.size()) run(entries[results[offset]].app);
        }
        else if (id >= Link && id < Link + 6) {
            int k = id - Link;
            if (kind == PanelKind::Quick) run(Destination(links[k]));
            else if (Grid() && k < 4) run(Destination(places[k]));
        }
        else if (id == Today) { month = 0; Later(); }
        else if (id == Dates) run(Destination(links[7]));
        else if (id == Settings) run(Destination(links[9]));
        else if (id == Mute) { g_sound.ToggleMute(); Later(); }
        else if (id >= MusicPrev && id <= MusicNext) g_sound.Command(id - MusicPlay);
    }
    static LRESULT CALLBACK Child(HWND b, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
        auto& v = *(View*)data;
        if (m == WM_NCDESTROY) RemoveWindowSubclass(b, Child, id);
        if (id != Query) {
            if (m == WM_ERASEBKGND) return 1;
            if (m == WM_PAINT) { PAINTSTRUCT ps{}; BeginPaint(b, &ps); EndPaint(b, &ps); return 0; }
            if (m == WM_MOUSEMOVE && v.hot != (int)id) {
                TRACKMOUSEEVENT track{ sizeof track, TME_LEAVE, b, 0 };
                TrackMouseEvent(&track); v.hot = (int)id; v.Highlight();
            }
            if (m == WM_MOUSELEAVE && v.hot == (int)id) { v.hot = 0; v.Highlight(); }
        }
        if (m == WM_SETFOCUS || m == WM_KILLFOCUS) v.Highlight();
        if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) PostMessageW(v.h, Hide, 0, 0);
        if (m == WM_IME_STARTCOMPOSITION) v.composing = true;
        if (m == WM_IME_ENDCOMPOSITION) v.composing = false;
        if (!v.composing && m == WM_KEYDOWN) {
            if (w == VK_ESCAPE) { v.Conceal(); return 0; }
            if (w == VK_TAB) { SetFocus(GetNextDlgTabItem(v.h, b, GetKeyState(VK_SHIFT) < 0)); return 0; }
            if (w == VK_RETURN) {
                if (id == Query && (v.Grid() || v.results.empty())) return 0;
                if (id != Volume) PostMessageW(v.h, Action, id == Query ? (UINT_PTR)(Result + v.selected % PageSize) : id, 0);
                return 0;
            }
            if (id == Query && w == 'A' && GetKeyState(VK_CONTROL) < 0) { SendMessageW(b, EM_SETSEL, 0, -1); return 0; }
            if (id == Query && !v.Grid() && (w == VK_UP || w == VK_DOWN)) {
                if (!v.results.empty()) {
                    v.selected = std::clamp(v.selected + (w == VK_UP ? -1 : 1), 0, (int)v.results.size() - 1);
                    int next = v.selected / PageSize;
                    if (next != v.page) { v.page = next; v.Later(); } else v.Highlight();
                }
                return 0;
            }
        }
        if (m == WM_CHAR && !v.composing && (w == VK_TAB || w == VK_RETURN || w == VK_ESCAPE || w == 1)) return 0;
        return DefSubclassProc(b, m, w, l);
    }
    LRESULT Message(UINT m, WPARAM w, LPARAM l) {
        switch (m) {
        case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE) PostMessageW(h, Hide, 0, 0); break;
        case Hide: {
            // UI Automation 给分层 EDIT 写入值时，Windows 也可能把子控件设为活动窗口。
            auto active = GetActiveWindow();
            if (active != h && !IsChild(h, active)) ShowWindow(h, SW_HIDE);
            return 0;
        }
        case WM_CLOSE: Conceal(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEWHEEL: Change(GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1); return 0;
        case WM_CTLCOLOREDIT:
            SetTextColor((HDC)w, dark ? RGB(245,248,255) : RGB(18,27,39));
            SetBkColor((HDC)w, dark ? RGB(36,39,46) : RGB(250,251,253));
            return (LRESULT)field;
        case WM_HSCROLL:
            if (!building && l && GetDlgCtrlID((HWND)l) == Volume && LOWORD(w) != TB_ENDTRACK) {
                g_sound.SetLevel((float)SendMessageW((HWND)l, TBM_GETPOS, 0, 0) / 100);
                Later();
            }
            return 0;
        case WM_COMMAND:
            if (!building && HIWORD(w) == BN_CLICKED && l && (HWND)l == GetDlgItem(h, LOWORD(w)))
                PostMessageW(h, Action, LOWORD(w), 0);
            if (edit && (HWND)l == edit && HIWORD(w) == EN_CHANGE) {
                wchar_t value[256]{};
                GetWindowTextW(edit, value, 256);
                query = logic::Lower(value);
                Match(); Later();
            }
            return 0;
        case Action: if (Visible()) Click((int)w); return 0;
        case WM_TIMER:
            if (w == 1 && Loading() && catalog->ready) {
                // 不在结果变多时把键盘选中的项目或已经翻到的页重置。
                int item = selected < (int)results.size() && selected > 0 ? results[selected] : -1;
                Merge(); Match();
                auto it = std::find(results.begin(), results.end(), item);
                if (it != results.end()) { selected = (int)(it - results.begin()); page = selected / PageSize; }
                if (!Grid()) Later();
            }
            return 0;
        case Redraw: pending = false; if (Visible()) Draw(); return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
    static LRESULT CALLBACK Proc(HWND window, UINT m, WPARAM w, LPARAM l) {
        auto v = (View*)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (!v) return DefWindowProcW(window, m, w, l);
        try { return v->Message(m, w, l); }
        catch (winrt::hresult_error const&) { ShowWindow(window, SW_HIDE); return 0; }
    }
};

Panels::Panels(Native native, Open open) : view_(std::make_unique<View>(std::move(native), std::move(open))) {}
Panels::~Panels() = default;
void Panels::Dismiss() { view_->Reset(); }
void Panels::Refresh(PanelKind kind) { if (view_->Visible() && view_->kind == kind) view_->Later(); }
bool Panels::Toggle(PanelKind kind, POINT anchor, const MonitorInfo& monitor, Look look, const vector<AppInfo>& desktop) {
    auto& v = *view_;
    bool close = v.Visible() && v.kind == kind;
    v.Reset();
    if (close) return true;
    v.kind = kind;
    v.width = v.Launcher() ? 508 : 406;
    v.height = v.Launcher() ? 544 : kind == PanelKind::Calendar ? 503 : g_sound.Media().has ? 456 : 385;
    RECT area = monitor.rc;
    MONITORINFO info{ sizeof info };
    if (GetMonitorInfoW(monitor.handle, &info)) area = info.rcWork;
    int pad = 10;
    int availW = area.right - area.left - pad * 2, availH = area.bottom - area.top - pad * 2;
    v.scale = std::min({ monitor.dpi / 96.f, (float)availW / v.width, (float)availH / v.height });
    if (v.scale < .65f) return false;
    int W = v.P(v.width), H = v.P(v.height);
    int x = std::clamp<int>(anchor.x - W / 2, area.left + pad, area.right - pad - W);
    int y = std::clamp<int>(anchor.y < (area.top + area.bottom) / 2 ? anchor.y + pad : anchor.y - H - pad,
                            area.top + pad, area.bottom - pad - H);
    INITCOMMONCONTROLSEX controls{ sizeof controls, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);
    WNDCLASSW wc{};
    wc.lpfnWndProc = View::Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"QiGlassPanel";
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName,
        (wstring(L"QiDock · ") + titles[(int)kind]).c_str(), WS_POPUP,
        x, y, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    if (!h) return false;
    try { v.Start(h, look, W, H, desktop); }
    catch (...) { v.Reset(); return false; }
    return true;
}
