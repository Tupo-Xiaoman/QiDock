#pragma once
#include "island.h"
#include "helper.h"
#include <mutex>

// 只有 --media 进程访问 Windows.Media.Control。两端只传值和 BGRA 像素，不共享对象或指针。
namespace media_bridge {
constexpr DWORD timeout = 1800;
constexpr DWORD version = 1, ack = 0x514D4F4B;
struct Header {
    DWORD protocol, flags, title, artist, width, height;
    double pos, len;
    ULONGLONG at;
    bool Valid() const {
        return protocol == version && flags <= 3 && title <= 32768 && artist <= 32768
            && width <= 640 && height <= 640 && width * height <= 640 * 200
            && (width == 0) == (height == 0)
            && std::isfinite(pos) && std::isfinite(len) && at <= GetTickCount64();
    }
};

inline bool Write(HANDLE out, const void* data, DWORD bytes) {
    DWORD sent = 0;
    return !bytes || (WriteFile(out, data, bytes, &sent, nullptr) && sent == bytes);
}

inline bool WriteSnapshot(HANDLE out, const MediaInfo& m) {
    auto& art = m.art;
    Header f{ version, (m.has ? 1u : 0u) | (m.playing ? 2u : 0u),
        (DWORD)std::min<size_t>(32768, m.title.size()), (DWORD)std::min<size_t>(32768, m.artist.size()),
        (DWORD)art.w, (DWORD)art.h, m.pos, m.len, m.at };
    return f.Valid() && art.px.size() == f.width * f.height
        && Write(out, &f, sizeof f)
        && Write(out, m.title.data(), f.title * 2) && Write(out, m.artist.data(), f.artist * 2)
        && Write(out, art.px.data(), f.width * f.height * 4);
}

inline bool ReadCommand(HANDLE in, wstring& cmd) {
    DWORD count = 0, n = 0;
    if (!ReadFile(in, &count, sizeof count, &n, nullptr) || n != sizeof count || !count || count > 64) return false;
    cmd.resize(count);
    return ReadFile(in, cmd.data(), count * 2, &n, nullptr) && n == count * 2;
}

inline bool ReadSnapshot(iconhelper::Child& child, MediaInfo& m) {
    Header f{};
    if (!child.Request(L"snapshot", &f, sizeof f, timeout) || !f.Valid()) return false;
    m.has = (f.flags & 1) != 0;
    m.playing = (f.flags & 2) != 0;
    m.pos = f.pos; m.len = f.len; m.at = f.at;
    m.title.resize(f.title); m.artist.resize(f.artist);
    m.art.w = (int)f.width; m.art.h = (int)f.height;
    m.art.px.resize((size_t)f.width * f.height);
    return (!f.title || child.Request({}, m.title.data(), f.title * 2, timeout))
        && (!f.artist || child.Request({}, m.artist.data(), f.artist * 2, timeout))
        && (m.art.px.empty() || child.Request({}, m.art.px.data(), f.width * f.height * 4, timeout));
}

// UI 只读本地快照、排队按钮操作。后台线程等待事件，读写管道时不持有 UI 需要的锁。
class Client {
    HWND window_;
    UINT message_;
    std::mutex lock_;
    MediaInfo current_;
    vector<wstring> pending_;
    bool ready_ = false;
    ULONGLONG manualAfter_ = 0;
    winrt::handle wake_{ CreateEventW(nullptr, FALSE, FALSE, nullptr) };
    std::jthread worker_;  // 先结束线程，再析构事件、队列和互斥量

    void Notify() const {
        if (window_) PostMessageW(window_, message_, 0, 0);
    }

    void Connect(std::stop_token stop) {
        SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
        winrt::handle changed{ CreateEventW(&sa, FALSE, FALSE, nullptr) };
        iconhelper::Child child;
        // 退出时先关闭管道让子进程正常收尾。卡住的请求由 Child 的限时机制处理。
        if (!changed || !child.Start(L"--media", {}, changed.get())) return;
        SetHandleInformation(changed.get(), HANDLE_FLAG_INHERIT, 0);
        HANDLE waits[]{ child.Process(), wake_.get(), changed.get() };
        DWORD initial = 15000;
        while (!stop.stop_requested()) {
            auto result = WaitForMultipleObjects(3, waits, FALSE, initial);
            if (stop.stop_requested()) return;
            if (result == WAIT_OBJECT_0 + 2) {
                MediaInfo fresh;
                if (!ReadSnapshot(child, fresh)) return;
                { std::lock_guard guard(lock_); current_ = std::move(fresh); ready_ = true; }
                initial = INFINITE;
                Notify();
            } else if (result == WAIT_OBJECT_0 + 1) {
                vector<wstring> batch;
                { std::lock_guard guard(lock_); pending_.swap(batch); }
                for (const auto& cmd : batch) {
                    DWORD resultCode = 0;
                    if (stop.stop_requested() || !child.Request(cmd, &resultCode, sizeof resultCode, timeout)
                        || resultCode != ack) return;
                }
            } else return; // 退出、初始化超时或等待失败
        }
    }

    void Run(std::stop_token stop) {
        constexpr DWORD retry[]{ 1000, 5000, 15000 };
        unsigned failures = 0;
        while (!stop.stop_requested()) {
            auto started = GetTickCount64();
            try { Connect(stop); } catch (...) {}
            if (stop.stop_requested()) return;
            auto now = GetTickCount64();
            if (now - started >= 60000) failures = 0;
            bool manual = failures >= std::size(retry);
            {
                std::lock_guard guard(lock_);
                ready_ = false;
                current_ = {};
                pending_.clear(); // 旧播放器的切歌、跳转等操作不能在新会话重放
                manualAfter_ = manual ? now + 60000 : 0;
                ResetEvent(wake_.get());
            }
            Notify();
            if (stop.stop_requested()) return;
            // 连续失败时暂停重试，一分钟后用户再次展开灵动岛才恢复。
            WaitForSingleObject(wake_.get(), manual ? INFINITE : retry[failures++]);
            if (manual) failures = 0;
        }
    }
public:
    Client(HWND window, UINT message) : window_(window), message_(message) {
        if (wake_) worker_ = std::jthread([this](std::stop_token stop) { Run(stop); });
    }
    ~Client() {
        worker_.request_stop();
        if (wake_) SetEvent(wake_.get());
    }
    MediaInfo Get() {
        std::lock_guard guard(lock_);
        return current_;
    }
    void Send(const wstring& command) {
        std::lock_guard guard(lock_);
        if (!ready_) {
            if (manualAfter_ && GetTickCount64() >= manualAfter_ && command == L"refresh") {
                manualAfter_ = 0;
                SetEvent(wake_.get());
            }
            return;
        }
        if (pending_.size() >= 16) return;
        if (command == L"refresh" && std::find(pending_.begin(), pending_.end(), command) != pending_.end()) return;
        pending_.push_back(command);
        SetEvent(wake_.get());
    }
};
}
