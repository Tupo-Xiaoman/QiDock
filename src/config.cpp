#include "common.h"
#include <cstdio>
#include <winrt/base.h>

Config g_cfg;

// 配置放在程序旁边的 QiDock.ini，删掉就恢复默认。
static wstring Get(const wstring& p, const wchar_t* sec, const wstring& key) {
    vector<wchar_t> b(2048);
    while (GetPrivateProfileStringW(sec, key.c_str(), L"", b.data(), (DWORD)b.size(), p.c_str()) == b.size() - 1)
        b.resize(b.size() * 2);
    return b.data();
}
// 整段读写，条目再多也只碰一次磁盘
static vector<std::pair<wstring, wstring>> Section(const wstring& p, const wchar_t* sec) {
    vector<wchar_t> b(1 << 16);
    // 缓冲不足时返回容量减二。不能把截断的末项当成完整路径再存回去。
    while (GetPrivateProfileSectionW(sec, b.data(), (DWORD)b.size(), p.c_str()) == b.size() - 2)
        b.resize(b.size() * 2);
    vector<std::pair<wstring, wstring>> r;
    for (wchar_t* q = b.data(); *q; q += wcslen(q) + 1) if (auto e = wcschr(q, L'=')) r.push_back({ wstring(q, e), e + 1 });
    return r;
}
using Entries = vector<std::pair<wstring, wstring>>;
using Changes = std::map<wstring, Entries>;

// 只接受程序写出的带 BOM 的 UTF-16 文件。打不开、半个字符、空文件都不能当作首次使用。
static bool ReadText(const wstring& name, wstring& out) {
    out.clear();
    winrt::file_handle f{ CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) };
    if (!f) return GetLastError() == ERROR_FILE_NOT_FOUND;
    LARGE_INTEGER n{};
    if (!GetFileSizeEx(f.get(), &n) || n.QuadPart < 2 || n.QuadPart % 2 || n.QuadPart > 64 * 1024 * 1024) return false;
    out.resize(n.LowPart / 2);
    DWORD got = 0;
    return ReadFile(f.get(), out.data(), n.LowPart, &got, nullptr) && got == n.LowPart
        && out[0] == 0xFEFF && out.find(L'\0') == wstring::npos;
}

// 同一目录里先完整写入、刷盘、校验，再用一次重命名提交。临时文件绝不覆盖已有文件。
struct Staged {
    wstring path;
    ~Staged() { if (!path.empty()) DeleteFileW(path.c_str()); }
    bool Write(const wstring& target, const wstring& text) {
        if (text.empty() || text.size() > 32 * 1024 * 1024) return false;
        auto name = target + L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L".tmp";
        winrt::file_handle f{ CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr) };
        if (!f) return false;
        path = std::move(name);
        DWORD written = 0, bytes = (DWORD)text.size() * 2;
        if (!WriteFile(f.get(), text.data(), bytes, &written, nullptr) || written != bytes || !FlushFileBuffers(f.get())) return false;
        f.close();
        wstring check;
        return ReadText(path, check) && check == text;
    }
    bool Commit(const wstring& target, bool replace = true) {
        if (!MoveFileExW(path.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) return false;
        path.clear();
        return true;
    }
};

static bool Update(Config& cfg, const Changes& changes) {
    wstring current;
    if (!ReadText(cfg.path, current) || current != cfg.saved) return false;
    // 原样保留所有未修改的分节，包括其他屏幕的坐标和旧版本的未知项。
    wstring next(1, 0xFEFF);
    bool skip = false;
    for (size_t start = 1; start < current.size();) {
        size_t end = current.find(L'\n', start);
        end = end == wstring::npos ? current.size() : end + 1;
        if (current[start] == L'[') {
            auto close = current.find(L']', start);
            if (close >= end) return false;
            skip = changes.contains(logic::Lower(current.substr(start + 1, close - start - 1)));
        }
        if (!skip) next.append(current, start, end - start);
        start = end;
    }
    if (next.size() > 1 && next.back() != L'\n') next += L"\r\n";
    for (const auto& [section, entries] : changes) {
        if (entries.empty()) continue;
        next += L"[" + section + L"]\r\n";
        for (const auto& [k, v] : entries) {
            if (k.empty() || k.find_first_of(L"=\r\n") != wstring::npos || v.find_first_of(L"\r\n") != wstring::npos) return false;
            next += k + L"=" + v + L"\r\n";
        }
    }
    if (current == next) return true;
    Staged file, backup;
    if (!file.Write(cfg.path, next)) return false;
    for (auto& [sec, entries] : changes) if (Section(file.path, sec.c_str()) != entries) return false;
    wstring bak = cfg.path + L".bak", latest;
    if (!current.empty() && (!backup.Write(bak, current) || !backup.Commit(bak))) return false;
    if (!ReadText(cfg.path, latest) || latest != current || !file.Commit(cfg.path, !current.empty())) return false;
    cfg.saved = std::move(next);
    return true;
}
static bool SaveChanges(Config& cfg, const Changes& changes) {
    // 杀毒、同步软件可能正好在读这个文件，等一小会儿再试。文件真被改动过就不必等。
    for (int i = 0; i < 8; i++) {
        if (Update(cfg, changes)) return true;
        wstring now;
        if (ReadText(cfg.path, now) && now != cfg.saved) break;
        Sleep(25);
    }
    if (cfg.saveError) cfg.saveError();
    return false;
}
struct Field { const wchar_t* name; int* i; bool* b; int lo, hi; };
static vector<Field> Fields(Config::Style& s) {
    return { { L"ink", &s.ink, nullptr, 0, 2 }, { L"clear", &s.clear, nullptr, 0, 100 }, { L"blur", &s.blur, nullptr, 0, 40 }, { L"radius", &s.radius, nullptr, 8, 56 },
        { L"rim", &s.rim, nullptr, 0, 150 }, { L"scale", &s.scale, nullptr, 75, 125 }, { L"accent", &s.accent, nullptr, 0, 7 }, { L"clock", &s.clock, nullptr, 0, 3 }, { L"tray", &s.tray, nullptr, 0, 2 },
        { L"names", nullptr, &s.names, 0, 1 }, { L"light", nullptr, &s.light, 0, 1 }, { L"wave", nullptr, &s.wave, 0, 1 }, { L"lock", nullptr, &s.lock, 0, 1 },
        { L"island", nullptr, &s.island, 0, 1 }, { L"day", nullptr, &s.day, 0, 1 },
        // 旧版默认写入的 glassPanels=1 不代表用户选择了精简菜单。
        { L"customPanels", nullptr, &s.customPanels, 0, 1 } };
}

bool Config::InitPath() {
    wchar_t exe[1024]{};
    DWORD n = GetModuleFileNameW(nullptr, exe, 1024);
    if (!n || n >= 1024) return false;
    path = exe;
    path = path.substr(0, path.rfind(L'\\') + 1) + L"QiDock.ini";
    return true;
}
bool Config::Load() {
    if (path.empty() && !InitPath()) return false;
    if (!ReadText(path, saved)) return false;
    if (saved.empty()) {
        firstRun = true;
        return true;
    }
    if (saved.find(L'[') == wstring::npos) return false;
    size = std::clamp((int)GetPrivateProfileIntW(L"dock", L"size", 50, path.c_str()), 32, 80);
    alwaysShow = GetPrivateProfileIntW(L"dock", L"alwaysShow", 0, path.c_str()) != 0;
    dockOrder.clear();
    for (const auto& [index, key] : Section(path, L"dockorder")) {
        if (index != std::to_wstring(dockOrder.size()) || key.empty() || dockOrder.size() >= 20000) {
            dockOrder.clear(); // 旧版或不完整记录只回退 Dock 顺序
            break;
        }
        dockOrder.push_back(key);
    }
    int n = GetPrivateProfileIntW(L"pins", L"count", -1, path.c_str());
    if (n < 0 || n > 10000) return false;
    for (int i = 0; i < n; i++) {
        auto k = std::to_wstring(i);
        AppInfo a;
        a.exe = Get(path, L"pins", k + L".exe");
        a.args = Get(path, L"pins", k + L".args");
        a.dir = Get(path, L"pins", k + L".dir");
        a.aumid = Get(path, L"pins", k + L".aumid");
        a.name = Get(path, L"pins", k + L".name");
        a.key = logic::Lower(a.aumid.empty() ? a.exe : a.aumid);
        if (a.key.empty()) return false;
        pins.push_back(a);
    }
    desk = GetPrivateProfileIntW(L"desk", L"on", 1, path.c_str()) != 0;
    made = GetPrivateProfileIntW(L"desk", L"made", 0, path.c_str()) != 0;
    oldIcons = GetPrivateProfileIntW(L"desk", L"oldIcons", 0, path.c_str()) != 0;
    focusMin = std::clamp((int)GetPrivateProfileIntW(L"desk", L"focus", 25, path.c_str()), 5, 180);
    countTo = std::clamp((int)GetPrivateProfileIntW(L"desk", L"countTo", 0, path.c_str()), 0, 3);
    n = GetPrivateProfileIntW(L"todo", L"count", 0, path.c_str());
    if (n < 0 || n > 100000) return false;
    for (int i = 0; i < n; i++) {
        auto t = Get(path, L"todo", std::to_wstring(i));
        if (t.size() < 2 || (t[0] != L'1' && t[0] != L'0')) return false;
        todo.push_back({ t[0] == L'1', t.substr(1) });
    }
    std::set<int> cardIds;
    for (auto& [k, v] : Section(path, L"cards")) {
        int w = 0, h = 0;
        if (swscanf_s(v.c_str(), L"%d,%d", &w, &h) != 2) { int s = std::clamp(_wtoi(v.c_str()), 0, 3); w = s ? 4 : 2; h = s == 2 ? 4 : s == 3 ? 6 : 2; }   // 旧版只有小中大长四种
        int uid = _wtoi(k.c_str());
        if (uid < 0 || uid >= 100000 || k != std::to_wstring(uid) || !cardIds.insert(uid).second) return false;
        cards.push_back({ uid, std::clamp(w, 2, 60), std::clamp(h, 2, 40) });
    }
    for (auto& [k, v] : Section(path, L"places")) places[k] = logic::Halve(v, [&](int u) { for (auto& c : cards) if (c.uid == u) return std::pair{ c.w, c.h }; return std::pair{ 2, 2 }; });
    for (auto& [k, v] : Section(path, L"boxes")) {
        if (k == L"inbox") { inbox = _wtoi(v.c_str()); continue; }
        int id = _wtoi(k.c_str());
        if (id < 0 || id >= 99900 || FindBox(id) || k != std::to_wstring(id)) return false;
        boxes.push_back({ id, v });
    }
    // 只有部分盒子数据时不能套用默认配置，否则下一次扫描就会覆盖剩余的手动分类。
    if (boxes.empty() && (made || !cards.empty() || !places.empty() || saved.find(L"[box.") != wstring::npos)) return false;
    if (!boxes.empty() || !cards.empty() || !places.empty()) made = true;
    for (auto& b : boxes) for (auto& [k, v] : Section(path, (L"box." + std::to_wstring(b.id)).c_str())) {
        if (v.empty() || k != std::to_wstring(b.items.size())) return false;
        b.items.push_back(v);
    }
    auto option = [&](const wchar_t* key, int fallback, int hi = 1) {
        int n = GetPrivateProfileIntW(L"desktopview", key, fallback, path.c_str());
        return n >= 0 && n <= hi ? n : fallback;
    };
    view = { option(L"size", 1, 2), option(L"sort", 0, 3), !!option(L"snap", 1),
        !!option(L"arrange", 0), !!option(L"show", 1), !!option(L"collect", 0), !!option(L"singleOpen", 0) };
    std::set<wstring, PathLess> assigned;
    for (const auto& b : boxes) assigned.insert(b.items.begin(), b.items.end());
    for (auto& [k, v] : Section(path, L"loose")) {
        auto sep = v.find(L'|');
        if (sep == wstring::npos || sep + 1 == v.size() || k != std::to_wstring(loose.size())) return false;
        int x = -1, y = -1;
        if (swscanf_s(v.c_str(), L"%d,%d", &x, &y) != 2 || x < -1 || x > 10000 || y < -1 || y > 10000 ||
            v.substr(0, sep) != std::to_wstring(x) + L"," + std::to_wstring(y)) return false;
        auto p = v.substr(sep + 1);
        if (!assigned.insert(p).second) return false;
        loose.push_back({ std::move(p), x, y });
    }
    for (auto& [k, v] : Section(path, L"style")) for (auto& f : Fields(style)) if (k == f.name) { int x = std::clamp(_wtoi(v.c_str()), f.lo, f.hi); if (f.i) *f.i = x; else *f.b = x != 0; }
    n = GetPrivateProfileIntW(L"screens", L"count", 0, path.c_str());
    if (n < 0 || n > 10000) return false;
    for (int i = 0; i < n; i++) {
        auto id = Get(path, L"screens", std::to_wstring(i));
        if (id.empty()) return false;
        homes.push_back(id);
    }
    wstring check;
    return ReadText(path, check) && check == saved;
}

// 带引号的键值与旧版 GetPrivateProfileStringW 的读取规则一致。
static wstring Quote(const wstring& value) { return L"\"" + value + L"\""; }
static wstring Number(int value) { return Quote(std::to_wstring(value)); }

bool Config::SaveDockOrder(const vector<wstring>& order) {
    if (order == dockOrder) return true;
    Changes delta;
    auto& section = delta[L"dockorder"];
    for (size_t i = 0; i < order.size(); ++i)
        section.emplace_back(std::to_wstring(i), order[i]);
    if (!SaveChanges(*this, delta)) return false;
    dockOrder = order;
    return true;
}

bool Config::Save() {
    Changes delta;
    delta[L"dock"] = { { L"size", Number(size) }, { L"alwaysShow", Number(alwaysShow) } };
    auto& p = delta[L"pins"];
    p.push_back({ L"count", Number((int)pins.size()) });
    for (size_t i = 0; i < pins.size(); i++) {
        auto k = std::to_wstring(i);
        p.push_back({ k + L".name", Quote(pins[i].name) });
        p.push_back({ k + L".exe", Quote(pins[i].exe) });
        if (!pins[i].args.empty()) p.push_back({ k + L".args", Quote(pins[i].args) });
        if (!pins[i].dir.empty()) p.push_back({ k + L".dir", Quote(pins[i].dir) });
        if (!pins[i].aumid.empty()) p.push_back({ k + L".aumid", Quote(pins[i].aumid) });
    }
    auto& s = delta[L"screens"];
    s.push_back({ L"count", Number((int)homes.size()) });
    for (size_t i = 0; i < homes.size(); i++) s.push_back({ std::to_wstring(i), Quote(homes[i]) });
    return SaveChanges(*this, delta);
}

static void DeskSections(const Config& c, Changes& delta, bool layout) {
    delta[L"desk"] = { { L"on", Number(c.desk) }, { L"made", Number(c.made) },
        { L"oldIcons", Number(c.oldIcons) }, { L"focus", Number(c.focusMin) }, { L"countTo", Number(c.countTo) } };
    auto& t = delta[L"todo"];
    t.push_back({ L"count", Number((int)c.todo.size()) });
    for (size_t i = 0; i < c.todo.size(); i++)
        t.push_back({ std::to_wstring(i), Quote((c.todo[i].first ? L"1" : L"0") + c.todo[i].second) });
    if (!layout) return;
    auto& cards = delta[L"cards"];
    for (auto& x : c.cards) cards.push_back({ std::to_wstring(x.uid), std::to_wstring(x.w) + L"," + std::to_wstring(x.h) });
    delta[L"places"] = Entries(c.places.begin(), c.places.end());
}
bool Config::SaveDesk(bool includeLayout) {
    Changes delta;
    DeskSections(*this, delta, includeLayout);
    return SaveChanges(*this, delta);
}
bool Config::SaveStyle() {
    Entries v;
    for (auto& f : Fields(style)) v.push_back({ f.name, std::to_wstring(f.i ? *f.i : (int)*f.b) });
    return SaveChanges(*this, { { L"style", std::move(v) } });
}
static void SurfaceSections(const Config& c, Changes& delta) {
    auto& v = c.view;
    delta[L"desktopview"] = { { L"size", Number(v.size) }, { L"sort", Number(v.sort) },
        { L"snap", Number(v.snap) }, { L"arrange", Number(v.arrange) },
        { L"show", Number(v.show) }, { L"collect", Number(v.collect) }, { L"singleOpen", Number(v.singleOpen) } };
    auto& files = delta[L"loose"];
    for (auto& f : c.loose) files.emplace_back(std::to_wstring(files.size()),
        std::to_wstring(f.x) + L"," + std::to_wstring(f.y) + L"|" + f.path);
}
bool Config::SaveSurface() {
    Changes delta;
    SurfaceSections(*this, delta);
    return SaveChanges(*this, delta);
}
bool Config::SaveBoxes(bool includeDesk, bool includeSurface) {
    Changes delta;
    if (includeSurface) SurfaceSections(*this, delta);
    if (includeDesk) DeskSections(*this, delta, true);
    for (auto& [k, v] : Section(path, L"boxes"))
        if (k != L"inbox" && !FindBox(_wtoi(k.c_str()))) delta[L"box." + k] = {};
    auto& h = delta[L"boxes"];
    h.push_back({ L"inbox", std::to_wstring(inbox) });
    for (auto& b : boxes) {
        h.push_back({ std::to_wstring(b.id), b.name });
        auto& v = delta[L"box." + std::to_wstring(b.id)];
        for (size_t i = 0; i < b.items.size(); i++) v.push_back({ std::to_wstring(i), b.items[i] });
    }
    return SaveChanges(*this, delta);
}

// 守护进程只访问独立的状态文件。不重写个人配置，也不轮换它的备份。
// 第一次升级兼容旧版留在主配置里的标记，之后以独立文件为准。
int Config::TaskbarDirty() {
    wstring state;
    if (!ReadText(path + L".recovery", state)) return -2;
    if (state.empty()) {
        int old = (int)GetPrivateProfileIntW(L"taskbar", L"original", -1, path.c_str());
        return old >= -1 && old <= 3 ? old : -2;
    }
    if (state == L"\xFEFF-1") return -1;
    if (state.size() != 2 || state[1] < L'0' || state[1] > L'3') return -2;
    return state[1] - L'0';
}
bool Config::SetTaskbarDirty(int v) {
    if (v < -1 || v > 3 || path.empty()) return false;
    Staged file;
    auto name = path + L".recovery";
    return file.Write(name, L"\xFEFF" + std::to_wstring(v)) && file.Commit(name) && TaskbarDirty() == v;
}
