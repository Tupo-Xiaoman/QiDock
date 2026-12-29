#pragma once
#include "common.h"
#include <winrt/base.h>
#include <atomic>
#include <thread>
#include <functional>

namespace iconhelper {

// 每个子进程只继承自己的管道端和可选的通知事件，避免其他子进程拖住 EOF。
class Child {
    winrt::handle process_, input_, output_, wake_;
    std::atomic<ULONGLONG> deadline_{};
    std::jthread watchdog_;

    void Watch(std::stop_token stop, std::stop_token parent) {
        std::stop_callback cancel(parent, [this] { SetEvent(wake_.get()); });
        std::stop_callback finish(stop, [this] { SetEvent(wake_.get()); });
        HANDLE waits[]{ process_.get(), wake_.get() };
        for (;;) {
            ULONGLONG now = GetTickCount64(), deadline = deadline_.load();
            if (parent.stop_requested() || (deadline && now >= deadline)) break;
            if (stop.stop_requested()) {
                if (WaitForSingleObject(process_.get(), 150) == WAIT_OBJECT_0) return;
                break;
            }
            DWORD wait = deadline ? (DWORD)(deadline - now) : INFINITE;
            auto rc = WaitForMultipleObjects(2, waits, FALSE, wait);
            if (rc == WAIT_OBJECT_0) return;
            if (rc == WAIT_FAILED) break;
        }
        // 只结束本对象创建的辅助进程，解除可能阻塞在 ReadFile / WriteFile 的后台线程。
        TerminateProcess(process_.get(), 1);
    }
public:
    ~Child() {
        input_.close();
        output_.close();
        // watchdog_ 在所有句柄释放之前自动取消并等待结束。
    }
    HANDLE Process() const noexcept { return process_.get(); }
    bool Start(const wstring& args, std::stop_token stop, HANDLE notify = nullptr) {
        wchar_t exe[1024]{};
        auto len = GetModuleFileNameW(nullptr, exe, 1024);
        if (!len || len >= 1024 || stop.stop_requested()) return false;
        SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
        winrt::handle in, out;
        wake_.attach(CreateEventW(nullptr, FALSE, FALSE, nullptr));
        if (!wake_ || !CreatePipe(in.put(), input_.put(), &sa, 8192)
            || !CreatePipe(output_.put(), out.put(), &sa, 65536)
            || !SetHandleInformation(input_.get(), HANDLE_FLAG_INHERIT, 0)
            || !SetHandleInformation(output_.get(), HANDLE_FLAG_INHERIT, 0)) return false;
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        if (!bytes) return false;
        vector<BYTE> storage(bytes);
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof si;
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = in.get();
        si.StartupInfo.hStdOutput = out.get();
        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        HANDLE handles[]{ in.get(), out.get(), notify };
        wstring cmd = L"\"" + wstring(exe) + L"\" " + args;
        if (notify) cmd += L" " + std::to_wstring(reinterpret_cast<uintptr_t>(notify));
        if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes)) return false;
        PROCESS_INFORMATION pi{};
        bool ok = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            handles, (notify ? 3 : 2) * sizeof(HANDLE), nullptr, nullptr) &&
            CreateProcessW(exe, cmd.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT,
                nullptr, nullptr, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
        if (!ok) return false;
        CloseHandle(pi.hThread);
        process_.attach(pi.hProcess);
        try { watchdog_ = std::jthread([this, stop](std::stop_token token) { Watch(token, stop); }); }
        catch (...) { TerminateProcess(process_.get(), 1); return false; }
        return true;
    }
    bool Request(const wstring& path, void* data, DWORD bytes, DWORD timeout) {
        deadline_ = GetTickCount64() + timeout;
        SetEvent(wake_.get());
        if (!path.empty()) {
            DWORD n = (DWORD)path.size(), sent = 0;
            if (!WriteFile(input_.get(), &n, sizeof n, &sent, nullptr) || sent != sizeof n
                || !WriteFile(input_.get(), path.data(), n * 2, &sent, nullptr) || sent != n * 2) return false;
        }
        for (DWORD got; bytes; bytes -= got, data = static_cast<BYTE*>(data) + got)
            if (!ReadFile(output_.get(), data, bytes, &got, nullptr) || !got) return false;
        deadline_ = 0;
        return true;
    }
};

inline void Load(const vector<wstring>& paths, int px, std::stop_token stop,
                 const std::function<void(const wstring&, Bitmap32&&)>& got, DWORD timeout = 3000) {
    if (px < 8 || px > 512) return;
    std::unique_ptr<Child> worker;
    for (auto& path : paths) {
        if (path.empty() || path.size() >= 32768) continue;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (stop.stop_requested()) return;
            if (!worker) {
                worker = std::make_unique<Child>();
                if (!worker->Start(L"--icons " + std::to_wstring(px), stop)) return;
            }
            Bitmap32 b{ px, px, vector<uint32_t>((size_t)px * px) };
            if (worker->Request(path, b.px.data(), (DWORD)b.px.size() * 4, timeout)) {
                got(path, std::move(b));
                break;
            }
            worker.reset();  // 超时或退出后用新进程重试一次；仍失败就跳过图像，入口及其位置不变。
        }
    }
}
}
