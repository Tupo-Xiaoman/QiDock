// 音量和正在播放的音乐。
#include "island.h"
#include "media_bridge.h"
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <shcore.h>
#include <wincodec.h>
#include <mutex>
#include <atomic>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

namespace wmc = winrt::Windows::Media::Control;
Sound g_sound;

static std::atomic<HWND> s_hwnd{};
static UINT s_volMsg;
static std::unique_ptr<media_bridge::Client> mediaClient;
using Session = wmc::GlobalSystemMediaTransportControlsSession;
using Manager = wmc::GlobalSystemMediaTransportControlsSessionManager;
using Status = wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus;
struct Playback {
    std::mutex lock, binding;
    winrt::handle changed;
    logic::MediaRequests requests;
    MediaInfo media;
    Manager manager{ nullptr };
    Session session{ nullptr };
    winrt::event_token properties{}, current{}, sessions{};
    vector<std::pair<Session, winrt::event_token>> players;
    void Unwatch() {
        for (auto& [x, t] : players) try { x.PlaybackInfoChanged(t); } catch (...) {}
        players.clear();
    }
    ~Playback() {
        Unwatch();
        if (session) try { session.MediaPropertiesChanged(properties); } catch (...) {}
        if (manager) {
            try { manager.CurrentSessionChanged(current); } catch (...) {}
            try { manager.SessionsChanged(sessions); } catch (...) {}
        }
    }
};
static winrt::com_ptr<IMMDeviceEnumerator> s_enum;
static winrt::com_ptr<IAudioEndpointVolume> s_vol;

struct VolumeEvents : winrt::implements<VolumeEvents, IAudioEndpointVolumeCallback> {
    IFACEMETHODIMP OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) noexcept override { if (auto h = s_hwnd.load()) PostMessageW(h, s_volMsg, 0, 0); return S_OK; }
};
struct DeviceEvents : winrt::implements<DeviceEvents, IMMNotificationClient> {
    IFACEMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) noexcept override { return S_OK; }
    IFACEMETHODIMP OnDeviceAdded(LPCWSTR) noexcept override { return S_OK; }
    IFACEMETHODIMP OnDeviceRemoved(LPCWSTR) noexcept override { return S_OK; }
    IFACEMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) noexcept override { return S_OK; }
    IFACEMETHODIMP OnDefaultDeviceChanged(EDataFlow f, ERole r, LPCWSTR) noexcept override {
        if (auto h = s_hwnd.load(); h && f == eRender && r == eMultimedia) PostMessageW(h, s_volMsg, 1, 0);      // 换了耳机或音箱
        return S_OK;
    }
};
static winrt::com_ptr<IAudioEndpointVolumeCallback> s_volEv;
static winrt::com_ptr<IMMNotificationClient> s_devEv;

static Bitmap32 Decode(winrt::Windows::Storage::Streams::IRandomAccessStreamReference const& ref) {
    Bitmap32 o;
    if (!ref) return {};
    auto open = ref.OpenReadAsync();
    if (!open) return {};
    auto ras = open.get();
    if (!ras) return {};
    winrt::com_ptr<IStream> st;
    winrt::check_hresult(CreateStreamOverRandomAccessStream(winrt::get_unknown(ras), IID_PPV_ARGS(st.put())));
    auto f = winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
    winrt::com_ptr<IWICBitmapDecoder> d;
    winrt::com_ptr<IWICBitmapFrameDecode> fr;
    winrt::com_ptr<IWICBitmapScaler> sc;
    winrt::com_ptr<IWICFormatConverter> cv;
    winrt::check_hresult(f->CreateDecoderFromStream(st.get(), nullptr, WICDecodeMetadataCacheOnDemand, d.put()));
    winrt::check_hresult(d->GetFrame(0, fr.put()));
    UINT w = 0, h = 0;
    winrt::check_hresult(fr->GetSize(&w, &h));
    if (!w || !h) return {};
    float k = std::min({ 1.f, 200.f / std::min(w, h), 640.f / std::max(w, h) });
    o.w = std::max(1, (int)(w * k)); o.h = std::max(1, (int)(h * k));
    winrt::check_hresult(f->CreateBitmapScaler(sc.put()));
    winrt::check_hresult(sc->Initialize(fr.get(), o.w, o.h, WICBitmapInterpolationModeFant));
    winrt::check_hresult(f->CreateFormatConverter(cv.put()));
    winrt::check_hresult(cv->Initialize(sc.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    o.px.resize((size_t)o.w * o.h);
    winrt::check_hresult(cv->CopyPixels(nullptr, o.w * 4, o.w * o.h * 4, (BYTE*)o.px.data()));
    return o;
}

// 会话切换或退出时，GetPlaybackInfo 可以成功返回空对象。等待下一次系统通知再读取。
static Status StatusOf(Session const& s) noexcept {
    try {
        if (s) {
            auto info = s.GetPlaybackInfo();
            if (info) return info.PlaybackStatus();
        }
    } catch (...) {}
    return Status::Closed;
}

static winrt::fire_and_forget Read(std::shared_ptr<Playback> state) {
    if (!state) co_return;
    MediaInfo m;
    Session s{ nullptr };
    unsigned long long request;
    {
        std::lock_guard g(state->lock);
        if (state->requests.closed) co_return;
        request = state->requests.Begin();
        s = state->session;
    }
    try {
        co_await winrt::resume_background();
        const auto st = StatusOf(s);
        wmc::GlobalSystemMediaTransportControlsSessionMediaProperties p{ nullptr };
        if (st != Status::Closed && st != Status::Stopped) {
            if (auto pending = s.TryGetMediaPropertiesAsync()) p = co_await pending;
        }
        if (p) {
            m.playing = st == Status::Playing;
            m.title = p.Title(); m.artist = p.Artist();
            winrt::Windows::Storage::Streams::IRandomAccessStreamReference art{ nullptr };
            try { art = p.Thumbnail(); } catch (...) {}
            m.has = !m.title.empty() && (m.playing || !m.artist.empty() || art);  // 排除暂停着、没歌手没封面的网页提示音
            m.at = GetTickCount64();
            if (auto t = s.GetTimelineProperties()) {
                m.pos = std::chrono::duration<double>(t.Position()).count();
                m.len = std::chrono::duration<double>(t.EndTime()).count();
            }
            {
                std::lock_guard g(state->lock);
                if (!state->requests.Accept(request)) co_return;
            }
            if (m.has && art) try { m.art = Decode(art); } catch (...) {}
        }
    } catch (...) {}
    std::lock_guard g(state->lock);
    if (!state->requests.Accept(request)) co_return;
    state->media = std::move(m);
    if (state->changed) SetEvent(state->changed.get());
}

static winrt::fire_and_forget Attach(std::shared_ptr<Playback> state, bool watch) {
    if (!state) co_return;
    try {
        co_await winrt::resume_background();
        std::lock_guard bind(state->binding);
        { std::lock_guard g(state->lock); if (state->requests.closed) co_return; }
        std::weak_ptr<Playback> weak = state;
        auto& mgr = state->manager;
        if (!mgr) co_return;
        auto sessions = watch ? mgr.GetSessions() : nullptr;
        if (watch) {
            state->Unwatch();
            if (sessions) for (auto const& x : sessions) {
                if (!x) continue;
                auto token = x.PlaybackInfoChanged([weak](auto&&, auto&&) { Attach(weak.lock(), false); });
                state->players.emplace_back(x, token);
            }
        }
        auto s = mgr.GetCurrentSession();
        if (StatusOf(s) != Status::Playing) {
            if (!watch) sessions = mgr.GetSessions();
            if (sessions) for (auto const& x : sessions) if (StatusOf(x) == Status::Playing) { s = x; break; }
        }
        if (state->session != s) {
            winrt::event_token token{};
            if (s) token = s.MediaPropertiesChanged([weak](auto&&, auto&&) { Read(weak.lock()); });
            if (state->session) try { state->session.MediaPropertiesChanged(state->properties); } catch (...) {}
            std::lock_guard g(state->lock);
            state->session = s;
            state->properties = token;
            state->requests.Begin();
        }
        Read(state);
    } catch (...) {}
}

static winrt::fire_and_forget Start(std::shared_ptr<Playback> state) {
    try {
        co_await winrt::resume_background();
        auto pending = Manager::RequestAsync();
        if (!pending) co_return;
        auto mgr = co_await pending;
        if (!mgr) co_return;
        std::lock_guard bind(state->binding);
        { std::lock_guard g(state->lock); if (state->requests.closed) co_return; }
        std::weak_ptr<Playback> weak = state;
        state->manager = mgr;
        state->current = mgr.CurrentSessionChanged([weak](auto&&, auto&&) { Attach(weak.lock(), false); });
        state->sessions = mgr.SessionsChanged([weak](auto&&, auto&&) { Attach(weak.lock(), true); });
        Attach(state, true);
    } catch (...) {}
}

void Sound::Init(HWND h, UINT vm, UINT mm) {
    s_hwnd = h; s_volMsg = vm;
    s_enum = winrt::try_create_instance<IMMDeviceEnumerator>(__uuidof(MMDeviceEnumerator));
    if (s_enum) {
        s_devEv = winrt::make<DeviceEvents>();
        s_enum->RegisterEndpointNotificationCallback(s_devEv.get());
    }
    s_volEv = winrt::make<VolumeEvents>();
    Rebind();
    try { mediaClient = std::make_unique<media_bridge::Client>(h, mm); } catch (...) {}
}
void Sound::Rebind() {
    if (s_vol) s_vol->UnregisterControlChangeNotify(s_volEv.get());
    s_vol = nullptr;
    winrt::com_ptr<IMMDevice> d;
    if (!s_enum || FAILED(s_enum->GetDefaultAudioEndpoint(eRender, eMultimedia, d.put()))) return;
    if (SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, s_vol.put_void())))
        s_vol->RegisterControlChangeNotify(s_volEv.get());
}
void Sound::Close() {
    s_hwnd = nullptr;
    mediaClient.reset();
    if (s_vol) s_vol->UnregisterControlChangeNotify(s_volEv.get());
    if (s_enum && s_devEv) s_enum->UnregisterEndpointNotificationCallback(s_devEv.get());
    s_vol = nullptr; s_enum = nullptr;
}
float Sound::Level(bool* mute) {
    float v = 0; BOOL m = FALSE;
    if (s_vol) { s_vol->GetMasterVolumeLevelScalar(&v); s_vol->GetMute(&m); }
    if (mute) *mute = m;
    return v;
}
void Sound::SetLevel(float v) {
    if (!s_vol) return;
    s_vol->SetMasterVolumeLevelScalar(std::clamp(v, 0.f, 1.f), nullptr);
    if (v > 0) s_vol->SetMute(FALSE, nullptr);
}
void Sound::ToggleMute() { bool m; Level(&m); if (s_vol) s_vol->SetMute(!m, nullptr); }
MediaInfo Sound::Media() { return mediaClient ? mediaClient->Get() : MediaInfo{}; }
void Sound::Refresh() { if (mediaClient) mediaClient->Send(L"refresh"); }
void Sound::Command(int c) {
    if (mediaClient) mediaClient->Send(c < 0 ? L"prev" : c > 0 ? L"next" : L"toggle");
}
void Sound::Seek(double sec) {
    if (mediaClient && std::isfinite(sec) && sec >= 0 && sec < (double)INT64_MAX / 1e7)
        mediaClient->Send(L"seek " + std::to_wstring((int64_t)(sec * 1e7)));
}

static bool MediaCommand(const std::shared_ptr<Playback>& player, const wstring& cmd) {
    if (cmd == L"refresh") { Read(player); return true; }
    Session s{ nullptr };
    { std::lock_guard guard(player->lock); s = player->session; }
    if (!s) return true;
    try {
        if (cmd == L"prev") s.TrySkipPreviousAsync();
        else if (cmd == L"next") s.TrySkipNextAsync();
        else if (cmd == L"toggle") s.TryTogglePlayPauseAsync();
        else if (cmd.starts_with(L"seek ")) {
            wchar_t* end = nullptr;
            auto ticks = _wcstoi64(cmd.c_str() + 5, &end, 10);
            if (end == cmd.c_str() + 5 || *end || ticks < 0 || ticks == INT64_MAX) return false;
            s.TryChangePlaybackPositionAsync(ticks);
        } else return false;
    } catch (...) {}
    return true;
}

// 与读图进程一样，父端关闭管道就退出。此分支不会创建桌面窗口、读写配置或接管任务栏。
int Sound::ServeMedia(HANDLE changed) {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD flags = 0;
    if (!changed || GetFileType(in) != FILE_TYPE_PIPE || GetFileType(out) != FILE_TYPE_PIPE
        || !GetHandleInformation(changed, &flags) || !(flags & HANDLE_FLAG_INHERIT)) return 2;
    try {
        winrt::init_apartment();
        auto player = std::make_shared<Playback>();
        player->changed.attach(changed);
        Start(player);
        wstring cmd;
        while (media_bridge::ReadCommand(in, cmd)) {
            if (cmd == L"snapshot") {
                MediaInfo current;
                { std::lock_guard guard(player->lock); current = player->media; }
                if (!media_bridge::WriteSnapshot(out, current)) break;
            } else {
                if (!MediaCommand(player, cmd) || !media_bridge::Write(out, &media_bridge::ack, sizeof media_bridge::ack)) break;
            }
        }
        { std::lock_guard guard(player->lock); player->requests.closed = true; }
        return 0;
    } catch (...) { return 1; }
}
