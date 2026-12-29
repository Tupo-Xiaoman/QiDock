// 音浪：听系统正在播放的声音，算出 64 根柱子的高度。只在需要时开一条线程，停了就完全退出。
#include "widgets.h"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <ks.h>
#include <ksmedia.h>
#include <atomic>
#include <complex>
#include <condition_variable>
#include <thread>

Spectrum g_spec;
static std::atomic<bool> s_sent{ false };
static std::mutex s_m;
static float s_bars[Spectrum::N];
static std::jthread s_thr;

static void Fft(std::complex<float>* a, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        std::complex<float> w = std::polar(1.f, -2 * logic::kPi / len);
        for (int i = 0; i < n; i += len) {
            std::complex<float> u = 1;
            for (int j = 0; j < len / 2; j++, u *= w) { auto x = a[i + j], y = a[i + j + len / 2] * u; a[i + j] = x + y; a[i + j + len / 2] = x - y; }
        }
    }
}

static void Listen(std::stop_token stop, HWND h, UINT msg) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    try {
        auto en = winrt::create_instance<IMMDeviceEnumerator>(__uuidof(MMDeviceEnumerator));
        winrt::com_ptr<IMMDevice> dev;
        winrt::com_ptr<IAudioClient> cl;
        winrt::com_ptr<IAudioCaptureClient> cap;
        WAVEFORMATEX* f = nullptr;
        winrt::check_hresult(en->GetDefaultAudioEndpoint(eRender, eMultimedia, dev.put()));
        winrt::check_hresult(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, cl.put_void()));
        winrt::check_hresult(cl->GetMixFormat(&f));
        const int ch = f->nChannels, rate = f->nSamplesPerSec;
        auto tag = f->wFormatTag;
        if (tag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
            auto& code = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(f)->SubFormat;
            if (code == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) tag = WAVE_FORMAT_IEEE_FLOAT;
            if (code == KSDATAFORMAT_SUBTYPE_PCM) tag = WAVE_FORMAT_PCM;
        }
        const bool floating = tag == WAVE_FORMAT_IEEE_FLOAT && f->wBitsPerSample == 32;
        const bool pcm16 = tag == WAVE_FORMAT_PCM && f->wBitsPerSample == 16;
        HRESULT hr = cl->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, f, nullptr);
        CoTaskMemFree(f);
        winrt::check_hresult(hr);
        if (ch < 1 || rate < 1 || (!floating && !pcm16)) throw winrt::hresult_error(E_NOTIMPL);
        winrt::check_hresult(cl->GetService(IID_PPV_ARGS(cap.put())));
        winrt::check_hresult(cl->Start());
        constexpr int L = 2048;
        vector<float> ring(L), win(L);
        vector<std::complex<float>> a(L);
        float bars[Spectrum::N]{};
        for (int i = 0; i < L; i++) win[i] = .5f - .5f * std::cos(2 * logic::kPi * i / L);
        int at = 0, quiet = 0;
        std::condition_variable_any wait;
        std::mutex clock;
        while (!stop.stop_requested()) {
            std::unique_lock lock(clock);
            wait.wait_for(lock, stop, std::chrono::milliseconds(quiet > 60 ? 120 : 24), [] { return false; });
            if (stop.stop_requested()) break;
            UINT32 n = 0;
            bool any = false;
            while (!stop.stop_requested()) {
                winrt::check_hresult(cap->GetNextPacketSize(&n));
                if (!n) break;
                BYTE* d; UINT32 fr; DWORD fl;
                if (FAILED(cap->GetBuffer(&d, &fr, &fl, nullptr, nullptr))) break;
                for (UINT32 i = 0; i < fr; i++) {
                    float v = 0;
                    if (d && !(fl & AUDCLNT_BUFFERFLAGS_SILENT)) for (int c = 0; c < std::min(ch, 2); c++) {
                        auto j = i * ch + c;
                        v += floating ? reinterpret_cast<const float*>(d)[j] : reinterpret_cast<const int16_t*>(d)[j] / 32768.f;
                    }
                    if (std::abs(v) > 1e-4f) any = true;
                    ring[at] = v * .5f; at = (at + 1) % L;
                }
                cap->ReleaseBuffer(fr);
            }
            quiet = any ? 0 : quiet + 1;
            if (quiet > 60) continue;
            if (any) {
                for (int i = 0; i < L; i++) a[i] = ring[(at + i) % L] * win[i];
                Fft(a.data(), L);
            }
            for (int b = 0; b < Spectrum::N; b++) {
                float lo = 45 * std::pow(280.f, b / (float)Spectrum::N), hi = 45 * std::pow(280.f, (b + 1) / (float)Spectrum::N), m = 0;
                int i0 = std::max(1, (int)(lo * L / rate)), i1 = std::max(i0 + 1, (int)(hi * L / rate));
                if (any) for (int i = i0; i < i1 && i < L / 2; i++) m = std::max(m, std::abs(a[i]));
                float db = 20 * std::log10(m / (L / 4) + 1e-7f) + b * .34f;      // 高音天生弱一些，补一点
                float v = std::clamp((db + 62) / 52, 0.f, 1.f);
                v *= v;
                bars[b] += (v - bars[b]) * (v > bars[b] ? .55f : .13f);          // 起得快，落得慢
            }
            { std::lock_guard g(s_m); std::copy(bars, bars + Spectrum::N, s_bars); }
            if (!s_sent.exchange(true)) PostMessageW(h, msg, 0, 0);
        }
        cl->Stop();
    } catch (...) {}
    { std::lock_guard g(s_m); std::fill(s_bars, s_bars + Spectrum::N, 0.f); }
    if (!stop.stop_requested()) PostMessageW(h, msg, 0, 0);
    CoUninitialize();
}

void Spectrum::Start(HWND h, UINT msg) {
    if (s_thr.joinable()) return;
    s_sent = false;
    try { s_thr = std::jthread(Listen, h, msg); } catch (...) {}
}
void Spectrum::Stop() {
    if (s_thr.joinable()) { s_thr.request_stop(); s_thr.join(); }
}
void Spectrum::Read(float* o) { s_sent = false; std::lock_guard g(s_m); std::copy(s_bars, s_bars + N, o); }
