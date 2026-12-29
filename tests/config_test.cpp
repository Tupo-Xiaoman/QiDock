// 只写入本次在临时目录里创建的测试文件。可选参数仅用于只读载入现有布局。
#include "../src/common.h"
#include "../src/surface_layout.h"
#include "../src/dock_order.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;
static int failures = 0;
static Config load(const fs::path& file) {
    Config c;
    c.path = file.wstring();
    bool ok = c.Load();
    if (!ok) fwprintf(stderr, L"Cannot load %s (%lu)\n", file.c_str(), GetLastError());
    assert(ok);
    c.saveError = [] { ++failures; };
    return c;
}
static void sameLayout(const Config& a, const Config& b) {
    assert(a.inbox == b.inbox && a.boxes.size() == b.boxes.size());
    for (size_t i = 0; i < a.boxes.size(); ++i) {
        assert(a.boxes[i].id == b.boxes[i].id && a.boxes[i].name == b.boxes[i].name);
        assert(a.boxes[i].items == b.boxes[i].items);
    }
    assert(a.places == b.places && a.cards.size() == b.cards.size());
    for (size_t i = 0; i < a.cards.size(); ++i) {
        auto x = a.cards[i], y = b.cards[i];
        assert(x.uid == y.uid && x.w == y.w && x.h == y.h);
    }
    assert(a.homes == b.homes && a.pins.size() == b.pins.size());
    for (size_t i = 0; i < a.pins.size(); ++i) {
        auto& x = a.pins[i]; auto& y = b.pins[i];
        assert(x.key == y.key && x.exe == y.exe && x.args == y.args && x.dir == y.dir && x.aumid == y.aumid && x.name == y.name);
    }
}
int wmain(int argc, wchar_t** argv) {
    auto root = fs::temp_directory_path() / (L"QiDock-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    assert(fs::create_directory(root));
    fs::path file = root / "test.ini";
    auto c = load(file);
    assert(c.firstRun && !c.style.customPanels);
    {
        auto legacy = root / "legacy.ini";
        wstring text = L"\xFEFF[pins]\r\ncount=0\r\n[style]\r\nglassPanels=1\r\n";
        { std::ofstream f(legacy, std::ios::binary); f.write((const char*)text.data(), text.size() * 2); }
        assert(!load(legacy).style.customPanels);
    }
    c.pins.push_back({ L"test.exe", L"Test.exe", L"--file=\"D:\\临时 目录\\A=B\"", L"D:\\", L"", L"绘画" });
    c.homes.push_back(L"显示器A");
    assert(c.Save());
    c.cards = { {100, 4, 2}, {101, 2, 2} };
    c.places[L"screen"] = L"24h|100,2,4,4,2;101,0,6,2,2";
    c.made = true;
    c.boxes = { {0, L"写字", {}}, {1, L"空盒", {}} };
    for (int i = 0; i < 1250; ++i) c.boxes[0].items.push_back(L"D:\\资料\\" + wstring(55, L'o') + std::to_wstring(i) + L"=1.txt");
    c.todo = { {true, L"等号=引号\""} };
    assert(c.SaveBoxes(true));
    {
        // 单独走真实保存/读取流程，验证一次拖动不重写任何已有分节。
        auto target = root / L"模拟底栏.ini";
        fs::copy_file(file, target);
        auto dock = load(target);
        assert(dock.dockOrder.empty());
        vector<Item> items(7);
        items[0].kind = Item::Start;
        items[1].kind = Item::Search;
        items[2].app = dock.pins[0]; items[2].pinned = true;
        items[3].app.key = L"d:\\临时 测试\\a=b.exe";
        items[4].kind = Item::Sep;
        items[5].kind = Item::Calendar; items[5].app.name = L"28";
        items[6].kind = Item::Trash;
        auto beforeMove = dockorder::Keys(items);
        auto moved = dockorder::Moved(items, 3, 0);
        assert(dockorder::Moved(items, -1, 1).empty() && dockorder::Moved(items, 2, 7).empty());
        assert(dockorder::Moved(items, 4, 1).empty() && dockorder::Moved(items, 1, 1).empty());
        assert(dock.SaveDockOrder(moved));
        auto changed = load(target);
        assert(changed.saved.starts_with(c.saved) && changed.dockOrder == moved);
        sameLayout(c, changed);
        assert(changed.Save() && changed.SaveStyle());
        assert(load(target).dockOrder == moved);
        items[5].app.name = L"29";
        dockorder::Apply(items, changed.dockOrder);
        assert(dockorder::Keys(items) == moved && !items[0].pinned && items[5].app.name == L"29");
        auto running = items[0];
        items.erase(items.begin());
        dockorder::Apply(items, changed.dockOrder);
        assert(items.size() == 6 && items.front().kind == Item::Start);
        items.push_back(running);
        dockorder::Apply(items, changed.dockOrder);
        assert(dockorder::Keys(items) == moved);
        assert(changed.SaveDockOrder(beforeMove));
        dockorder::Apply(items, load(target).dockOrder);
        assert(dockorder::Keys(items) == beforeMove);
        items.emplace_back().app.key = L"other";
        dockorder::Apply(items, beforeMove);
        assert(items[4].app.key == L"other" && items[5].kind == Item::Sep);
        // 外部刚写过文件时，失败的移动也不能破坏已保存的布局。
        auto stale = load(target);
        stale.saveError = nullptr;
        changed.size += 2;
        assert(changed.Save());
        assert(!stale.SaveDockOrder(moved) && stale.dockOrder == beforeMove);
        assert(load(target).saved == changed.saved);
        puts("Dock order OK: saved and reloaded independently, undo, calendar, temporary app, conflict, boxes unchanged");
    }
    {
        surface::Grid grid({ 0,0,300,200 },100,100,0, { {0,0,100,200} });
        RECT a{}, b{}, r{};
        assert(grid.Place({ 0,0 }, true, a) && a.left == 100 && a.top == 0);
        assert(grid.Place({ 0,0 }, true, b) && !surface::Intersects(a,b));
        assert(grid.Place({ -1,-1 }, true, r) && grid.Place({ -1,-1 }, true, r) && !grid.Place({ -1,-1 }, true, r));
        grid.ClearPage();
        assert(grid.Place({ 173,86 }, false, a) && a.left == 123 && a.top == 36);
        assert(!grid.Place({ 173,86 }, false, b));
        grid.ClearPage();
        assert(grid.Place({ 299,199 }, true, b) && b.left == 200 && b.top == 100);
        auto pos = surface::Position(L"test", { 960,270 }, 1920,1080);
        assert(pos.x == 5000 && pos.y == 2500);
        assert(!c.oldIcons && !c.view.collect && !c.view.arrange && c.view.snap && c.view.show && c.view.size == 1 && !c.view.singleOpen);
        c.loose = { { L"D:\\桌面\\新建 A=1.txt", 1288, 9400 }, { L"D:\\桌面\\文件夹" } };
        c.view = { 2,3,false,true,false,true,true };
        assert(c.SaveSurface());
        auto saved = load(file);
        assert(saved.loose.size() == 2 && saved.loose[0].x == 1288 && saved.loose[0].y == 9400 &&
            saved.loose[0].path == c.loose[0].path && saved.loose[1].x == -1);
        assert(saved.view.size == 2 && saved.view.sort == 3 && saved.view.arrange && saved.view.collect &&
            !saved.view.snap && !saved.view.show && saved.view.singleOpen);
        sameLayout(c, saved);
        c.loose.clear(); c.view = {};
        assert(c.SaveSurface() && load(file).loose.empty());
        puts("surface OK: card exclusion, collisions, page, free placement, UTF-16 names, view settings");
    }
    auto after = load(file);
    sameLayout(c, after);
    assert(c.todo == after.todo);
    after.style.ink = 2;
    after.style.customPanels = true;
    assert(after.SaveStyle());
    assert(load(file).style.customPanels);
    auto bak = load(file.wstring() + L".bak");
    assert(bak.saved == c.saved);
    sameLayout(c, bak);
    assert(after.SaveBoxes() && after.SaveDesk() && after.SaveDesk(true));
    sameLayout(c, load(file));
    auto before = after.saved;
    assert(after.SetTaskbarDirty(2) && after.TaskbarDirty() == 2 && after.SetTaskbarDirty(-1));
    assert(after.TaskbarDirty() == -1 && load(file).saved == before);
    after.boxes[0].items[0] = L"bad\r\n[boxes]";
    assert(!after.SaveBoxes() && load(file).saved == before);
    auto blocked = load(file);
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(h != INVALID_HANDLE_VALUE);
    blocked.style.clear = 9;
    assert(!blocked.SaveStyle());
    CloseHandle(h);
    assert(load(file).saved == before);
    h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(h != INVALID_HANDLE_VALUE);
    std::thread brief([h] { Sleep(60); CloseHandle(h); });     // 只被占用一小会儿：等一下就该存成功
    blocked.style.clear = 9;
    assert(blocked.SaveStyle() && failures == 2);
    brief.join();
    blocked.style.clear = 10;
    auto stale = load(file);
    assert(blocked.SaveStyle());
    assert(!stale.SaveStyle() && load(file).saved == blocked.saved);
    assert(failures == 3);
    auto bad = root / "broken.ini";
    for (wstring badText : { L"\xFEFF[pins]\r\ncount=0\r\n[box.3]\r\n0=D:\\kept.txt\r\n",
                             L"\xFEFF[pins]\r\ncount=1\r\n",
                             L"\xFEFF[pins]\r\ncount=0\r\n[boxes]\r\n0=box\r\n[box.0]\r\n1=D:\\gap.txt\r\n" }) {
        { std::ofstream f(bad, std::ios::binary); f.write((const char*)badText.data(), badText.size() * 2); }
        Config broken; broken.path = bad.wstring();
        assert(!broken.Load() && !broken.firstRun && fs::file_size(bad) == badText.size() * 2);
    }
    printf("config OK: 1250 entries, UTF-16, quoting, backup, denied replace, concurrent edit, independent recovery, malformed files\n");
    if (argc > 1) {
        auto original = load(fs::absolute(argv[1]));
        auto copy = root / "layout.ini";
        assert(fs::copy_file(argv[1], copy));
        auto trial = load(copy);
        sameLayout(original, trial);
        vector<Item> row;
        row.emplace_back().kind = Item::Start;
        row.emplace_back().kind = Item::Search;
        for (auto& pin : trial.pins) {
            auto& item = row.emplace_back();
            item.app = pin;
            item.pinned = true;
        }
        row.emplace_back().kind = Item::Sep;
        row.emplace_back().kind = Item::Trash;
        auto reordered = dockorder::Moved(row, 1, (int)row.size() - 1);
        assert(trial.SaveDockOrder(reordered));
        auto checkOrder = load(copy);
        assert(checkOrder.dockOrder == reordered);
        sameLayout(original, checkOrder);
        assert(trial.SaveDockOrder(original.dockOrder));
        assert(load(copy).dockOrder == original.dockOrder);
        sameLayout(original, load(copy));
        puts("Layout copy OK: reorder, reload and undo without changing boxes, cards or pins");
        for (bool mode : { true, false }) {
            trial.oldIcons = mode;
            assert(trial.SaveDesk());
            auto switched = load(copy);
            assert(switched.oldIcons == mode);
            sameLayout(original, switched);
        }
        trial.loose.push_back({ L"D:\\测试\\自定义桌面=1.txt", 4723, 6053 });
        assert(trial.SaveSurface());
        sameLayout(original, load(copy));
        trial.loose.pop_back();
        assert(trial.SaveSurface());
        trial.style.day = !trial.style.day;
        assert(trial.SaveStyle() && trial.SaveDesk() && trial.SaveBoxes() && trial.SaveDesk(true) && trial.Save());
        sameLayout(original, load(copy));
        assert(load(fs::absolute(argv[1])).saved == original.saved);
        size_t n = 0;
        for (auto& b : original.boxes) n += b.items.size();
        printf("layout OK: %zu boxes, %zu items in order, %zu cards, %zu screen layouts, %zu pins\n",
            original.boxes.size(), n, original.cards.size(), original.places.size(), original.pins.size());
    }
    for (const auto& item : fs::directory_iterator(root)) {
        assert(item.is_regular_file());
        fs::remove(item.path());
    }
    fs::remove(root);
}
