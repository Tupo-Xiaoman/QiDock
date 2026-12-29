#include "../src/logic.h"
#include <cstdio>
using namespace logic;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
int main() {
    {
        long long last = -1;
        CHECK(EngineLoad(last, 9000, 100) == 0);
        CHECK(EngineLoad(last, 9050, 100) == .5f);
        CHECK(EngineLoad(last, -1, 100) == 0);
        CHECK(EngineLoad(last, 9500, 100) == 0);
        CHECK(EngineLoad(last, 20, 100) == 0);
        CHECK(EngineLoad(last, 220, 100) == 1);
        NetworkTotals delta;
        AddTraffic(delta, { 500, 500 }, { 600, 510 });
        AddTraffic(delta, { 200, 100 }, { 20, 150 });
        CHECK(delta.down == 100 && delta.up == 60);
    }
    Screen lap{ L"LAP", true, false }, home{ L"HOME", false, true }, proj{ L"PROJ", false, true }, virt{ L"VIRT", false, true, true };
    std::vector<std::wstring> homes{ L"HOME" };
    CHECK(PickDockScreen({ lap, home }, homes) == 1);          // 宿舍
    CHECK(PickDockScreen({ lap }, homes) == 0);                // 外出
    CHECK(PickDockScreen({ proj, lap }, homes) == 1);          // 教室投影仪不抢 Dock
    CHECK(PickDockScreen({ virt, lap }, homes) == 1);          // 远程虚拟屏不抢
    CHECK(PickDockScreen({ virt, lap }, { L"VIRT" }) == 1);   // 即使旧配置把虚拟屏记成了常用屏
    CHECK(PickDockScreen({ home }, homes) == 0);               // 合盖只用大屏
    CHECK(PickDockScreen({ proj }, homes) == 0);               // 合盖接陌生屏
    CHECK(PickDockScreen({ proj, home, lap }, homes) == 1);
    CHECK(PickDockScreen({}, homes) == -1);
    CHECK(SceneKey({ lap, home }) == SceneKey({ home, lap }));
    CHECK(SceneKey({ lap, home }) != SceneKey({ lap }));
    CHECK(SameApp(L"d:\\apps\\wx\\weixin.exe", L"d:\\apps\\wx\\4.1\\weixin.exe"));
    CHECK(!SameApp(L"d:\\apps\\a\\app.exe", L"d:\\apps\\b\\app.exe"));
    CHECK(!SameApp(L"d:\\apps\\a\\x.exe", L"d:\\apps\\a\\y.exe"));
    const float R = 145, pitch = 58;
    for (float m = 0; m < 600; m += 7) {
        CHECK(std::abs(Magnified(m, m, R, 1) - m) < 1e-3f);    // 光标下的点不动
        float prev = -1e9f;
        for (float x = 0; x < 600; x += pitch) {
            float p = Magnified(x, m, R, 1);
            CHECK(p > prev);                                   // 顺序不乱
            if (prev > -1e8f) {
                float half = (ScaleAt(x, m, R, 1) + ScaleAt(x - pitch, m, R, 1)) * 25;
                CHECK(p - prev >= half - 1.f);                 // 放大后互不重叠
            }
            prev = p;
        }
    }
    int L[][5] = { { 2024, 2, 10, 1, 1 }, { 2024, 9, 20, 8, 18 }, { 2025, 5, 1, 4, 4 }, { 2025, 12, 10, 11, 21 }, { 2026, 7, 21, 6, 8 }, { 2027, 3, 1, 1, 24 }, { 2027, 10, 10, 9, 11 }, { 2028, 5, 20, 4, 26 }, { 2028, 12, 29, 12, 14 }, { 2029, 8, 9, 6, 30 }, { 2030, 3, 20, 2, 17 }, { 2030, 10, 29, 10, 3 }, { 2031, 6, 9, 5, 20 }, { 2032, 1, 18, 13, 6 }, { 2032, 8, 28, 7, 23 }, { 2033, 4, 8, 3, 9 }, { 2033, 11, 17, 10, 26 }, { 2034, 6, 28, 5, 13 }, { 2035, 2, 6, 12, 29 }, { 2035, 9, 17, 8, 16 }, { 2036, 4, 27, 4, 2 }, { 2036, 12, 6, 11, 19 }, { 2037, 7, 17, 6, 5 }, { 2038, 2, 25, 1, 22 }, { 2038, 10, 6, 9, 8 }, { 2039, 5, 17, 4, 25 }, { 2039, 12, 26, 12, 11 }, { 2040, 8, 5, 6, 28 }, { 2041, 3, 16, 2, 15 }, { 2041, 10, 25, 10, 1 }, { 2042, 6, 5, 5, 18 }, { 2043, 1, 14, 13, 4 }, { 2043, 8, 25, 7, 21 }, { 2044, 4, 4, 3, 7 }, { 2044, 11, 13, 10, 24 }, { 2045, 6, 24, 5, 10 }, { 2046, 2, 2, 12, 27 }, { 2046, 9, 13, 8, 13 }, { 2047, 4, 24, 3, 30 }, { 2047, 12, 3, 11, 17 }, { 2048, 7, 13, 6, 3 }, { 2049, 2, 21, 1, 20 }, { 2049, 10, 2, 9, 6 }, { 2050, 5, 13, 4, 23 }, { 2050, 12, 22, 12, 9 }, { 2051, 8, 2, 6, 26 }, { 2052, 3, 12, 2, 12 }, { 2052, 10, 21, 9, 29 }, { 2053, 6, 1, 4, 15 }, { 2054, 1, 10, 12, 2 }, { 2054, 8, 21, 7, 18 }, { 2055, 4, 1, 3, 5 }, { 2055, 11, 10, 10, 22 }, { 2056, 6, 20, 5, 8 }, { 2057, 1, 29, 12, 25 }, { 2057, 9, 9, 8, 11 }, { 2058, 4, 20, 3, 28 }, { 2058, 11, 29, 11, 14 }, { 2059, 7, 10, 6, 1 }, { 2060, 2, 18, 1, 17 } };                              // 对照值来自系统自带的农历
    for (auto& v : L) { auto l = Lunar(v[0], v[1], v[2]); CHECK(l.index == v[3] && l.day == v[4]); }
    CHECK(LunarText(Lunar(2026, 12, 23)) == L"冬月十五");
    CHECK(LunarText(Lunar(2025, 8, 1)) == L"闰六月初八");
    CHECK(LunarText(Lunar(2027, 2, 5)) == L"腊月廿九");
    CHECK(LunarText(Lunar(2027, 2, 6)) == L"正月初一");
    CHECK(DayNumber(2027, 2, 6) - DayNumber(2026, 12, 23) == 45);
    CHECK(Weekday(2026, 12, 23) == 3 && Weekday(2027, 1, 1) == 5 && MonthDays(2028, 2) == 29 && MonthDays(2026, 8) == 31 && MonthDays(2026, 11) == 30);
    CHECK(BoxOf(L"Obsidian", L".lnk", false) == Study && BoxOf(L"剪映专业版", L".lnk", false) == Create && BoxOf(L"微信开发者工具", L".lnk", false) == Code);
    CHECK(BoxOf(L"微信", L".lnk", false) == Media && BoxOf(L"测评题目", L".md", false) == Docs && BoxOf(L"文艺部", L"", true) == Docs && BoxOf(L"迅雷", L".lnk", false) == Tools);
    CHECK(BoxOf(L"Codex", L".lnk", false) == Ai);
    {
        MediaRequests q;
        auto older = q.Begin(), newer = q.Begin();
        CHECK(!q.Accept(older) && q.Accept(newer));
        q.closed = true;
        CHECK(!q.Accept(newer));
        CHECK(Preview(0, 1).count == 0 && Preview(8, 0).pages == 1);
        CHECK(Preview(9, 1).start == 8 && Preview(9, 1).count == 1 && Preview(9, 1).pages == 2);
        CHECK(Preview(8, 1).index == 0 && Preview(17, -1).index == 0);
        for (int total = 1; total <= 128; ++total) {
            int seen = 0;
            for (int i = 0; i < Preview(total, 0).pages; ++i) {
                auto p = Preview(total, i);
                CHECK(p.start == seen && p.count <= 8 && p.count >= 1);
                seen += p.count;
            }
            CHECK(seen == total);
        }
    }
    CHECK(BoxOf(L"Visual Studio Code", L".lnk", false) == Code);
    {
        FocusSession f;
        f.Reset(25);
        CHECK(f.Idle(25) && f.Left(10) == 1500000);
        CHECK(f.StartTask(L"完成初稿", 25, 5000));
        CHECK(!f.StartTask(L"另一件事", 25, 6000) && f.title == L"完成初稿");
        auto rebuilt = f;
        CHECK(rebuilt.Running() && rebuilt.Left(9000) == 1496000);
        rebuilt.Pause(10000);
        CHECK(!rebuilt.Running() && rebuilt.Left(80000) == 1495000);
        CHECK(!rebuilt.StartTask(L"另一件事", 25, 85000));
        rebuilt.Start(90000);
        CHECK(rebuilt.Left(1584999) == 1 && rebuilt.Left(1585000) == 0 && rebuilt.Left(1600000) == 0);
        rebuilt.Reset(15);
        CHECK(rebuilt.Idle(15) && rebuilt.title.empty() && rebuilt.Left(1600000) == 900000);
    }
    {   // 桌面网格
        auto clean = [](const std::vector<Slot>& v, int c, int r) { for (auto& a : v) if (a.x >= 0 && !Fits(v, a, c, r)) return false; return true; };
        auto of = [](const std::vector<Slot>& v, int id) { for (auto& a : v) if (a.id == id) return a; return Slot{}; };
        std::vector<Slot> v{ { 1, 0, 0, 2, 1 }, { 2, 0, 1, 2, 1 }, { 3, 10, 0, 2, 1 }, { 4, 10, 1, 1, 1 }, { 5, 11, 1, 1, 1 } };
        auto a = Arrange(v, { 3, 0, 0, 2, 1 }, 12, 6);
        CHECK(clean(a, 12, 6) && a.size() == 5 && of(a, 3).x == 0 && of(a, 1).x >= 0 && of(a, 2).y == 1 && of(a, 4).x == 10);
        a = Arrange(v, { 4, 50, 50, 1, 1 }, 12, 6);
        CHECK(clean(a, 12, 6) && of(a, 4).x == 11 && of(a, 4).y == 5);
        a = Refit(v, 12, 9, 5);
        CHECK(clean(a, 9, 5) && of(a, 1).x == 0 && of(a, 3).x == 7 && of(a, 5).x == 8);
        a = Refit(v, 12, 2, 2);                                  // 放不下时宁可藏起来，也不重叠
        CHECK(clean(a, 2, 2) && a.size() == 5);
        CHECK(Lost(v, a) && !Lost(v, v) && !Lost(a, a));
        CHECK(BoxCols(192) == 2 && BoxCols(296) == 3 && BoxCols(400) == 5 && BoxCols(504) == 6 && BoxRows(192) == 2 && BoxRows(296) == 3 && BoxRows(400) == 5 && BoxRows(608) == 8);
        auto half = [](int u) { return u == 101 ? std::pair{ 4, 6 } : std::pair{ 4, 2 }; };
        CHECK(Halve(L"12|0,0,0;101,10,3", half) == L"24h|0,0,0,4,2;101,20,6,4,6" && Halve(L"24h|0,0,0,4,2", half) == L"24h|0,0,0,4,2" && Halve(L"12|", half) == L"24h|");
        unsigned r = 7; auto rnd = [&](int n) { r = r * 1103515245 + 12345; return (int)((r >> 16) % n); };
        a = v;
        for (int i = 0; i < 4000; i++) { auto m = a[rnd((int)a.size())]; m.x = rnd(14) - 1; m.y = rnd(8) - 1; m.w = 1 + rnd(2); m.h = 1 + rnd(3); a = Arrange(a, m, 12, 6); CHECK(clean(a, 12, 6) && a.size() == 5); }
    }
    printf(bad ? "%d failed\n" : "all passed\n", bad);
    return bad != 0;
}
