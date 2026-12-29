// 仅启动自身的控制台子进程模拟读图。故意阻塞、退出、返回半个图像，核对重试及取消。
#include "../src/helper.h"
#include <cassert>
#include <cstdio>

static bool readAll(HANDLE h, void* dst, DWORD size) {
    for (DWORD n = 0; size; size -= n, dst = (char*)dst + n)
        if (!ReadFile(h, dst, size, &n, nullptr) || !n) return false;
    return true;
}
static int serve(int px) {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    for (DWORD n; readAll(in, &n, sizeof n) && n && n < 32768;) {
        wstring path(n, L'\0');
        if (!readAll(in, path.data(), n * 2)) return 2;
        if (path == L"stall") Sleep(15000);
        if (path == L"exit") return 3;
        DWORD sent = 0;
        vector<unsigned> pixels(px * px, n);
        if (path == L"partial") { WriteFile(out, pixels.data(), 4, &sent, nullptr); return 0; }
        if (!WriteFile(out, pixels.data(), (DWORD)pixels.size() * 4, &sent, nullptr)) return 4;
    }
    return 0;
}
int wmain(int argc, wchar_t** argv) {
    if (argc > 2 && wstring(argv[1]) == L"--icons") return serve(_wtoi(argv[2]));
    auto start = GetTickCount64();
    vector<wstring> paths{ L"first", L"stall", L"middle", L"exit", L"partial", wstring(15000, L'x'), L"last" };
    vector<wstring> received;
    iconhelper::Load(paths, 192, {}, [&](const wstring& p, Bitmap32&& b) {
        assert(b.w == 192 && b.px.size() == 192 * 192 && b.px.front() == p.size() && b.px.back() == p.size());
        received.push_back(p);
    }, 900);
    assert((received == vector<wstring>{ paths[0], paths[2], paths[5], paths[6] }));
    auto elapsed = GetTickCount64() - start;
    assert(elapsed < 12000 && elapsed >= 1600);
    start = GetTickCount64();
    std::jthread pending([](std::stop_token token) {
        iconhelper::Load({ L"stall" }, 50, token, [](auto&, auto&&) { assert(false); }, 12000);
    });
    Sleep(150);
    pending.request_stop();
    pending.join();
    auto shutdown = GetTickCount64() - start;
    assert(shutdown < 4000);
    printf("helper OK: stall, retry, exit, partial reply, long input, next icon (%llu ms), cancel (%llu ms)\n", elapsed, shutdown);
}
