// 用真实的 C++/WinRT 接口模拟系统成功返回空对象，不操作用户的播放器。
#include "../src/sound.cpp"
#include <cassert>
#include <cstdio>

namespace wf = winrt::Windows::Foundation;
using PlaybackInfo = wmc::GlobalSystemMediaTransportControlsSessionPlaybackInfo;
using Properties = wmc::GlobalSystemMediaTransportControlsSessionMediaProperties;
using Timeline = wmc::GlobalSystemMediaTransportControlsSessionTimelineProperties;
using Operation = wf::IAsyncOperation<Properties>;
using Action = wf::IAsyncOperation<bool>;

struct TestInfo : winrt::implements<TestInfo, wmc::IGlobalSystemMediaTransportControlsSessionPlaybackInfo> {
    Status status;
    explicit TestInfo(Status s) : status(s) {}
    Status PlaybackStatus() { return status; }
    wmc::GlobalSystemMediaTransportControlsSessionPlaybackControls Controls() { return nullptr; }
    wf::IReference<winrt::Windows::Media::MediaPlaybackType> PlaybackType() { return nullptr; }
    wf::IReference<winrt::Windows::Media::MediaPlaybackAutoRepeatMode> AutoRepeatMode() { return nullptr; }
    wf::IReference<double> PlaybackRate() { return nullptr; }
    wf::IReference<bool> IsShuffleActive() { return nullptr; }
};

struct TestProperties : winrt::implements<TestProperties, wmc::IGlobalSystemMediaTransportControlsSessionMediaProperties> {
    winrt::hstring Title() { return L"Test"; }
    winrt::hstring Artist() { return L"Fixture"; }
    winrt::hstring Subtitle() { return {}; }
    winrt::hstring AlbumArtist() { return {}; }
    winrt::hstring AlbumTitle() { return {}; }
    int32_t TrackNumber() { return 0; }
    int32_t AlbumTrackCount() { return 0; }
    wf::Collections::IVectorView<winrt::hstring> Genres() { return nullptr; }
    wf::IReference<winrt::Windows::Media::MediaPlaybackType> PlaybackType() { return nullptr; }
    winrt::Windows::Storage::Streams::IRandomAccessStreamReference Thumbnail() { return nullptr; }
};

enum class Mode { NoInfo, Error, Stopped, NoOperation, NoResult, Playing, Paused };
struct TestSession : winrt::implements<TestSession, wmc::IGlobalSystemMediaTransportControlsSession> {
    Mode mode = Mode::NoInfo;
    std::atomic<int> reads{};
    PlaybackInfo GetPlaybackInfo() {
        if (mode == Mode::NoInfo) return nullptr;
        if (mode == Mode::Error) throw winrt::hresult_error(E_FAIL);
        auto status = mode == Mode::Stopped ? Status::Stopped :
                      mode == Mode::Paused ? Status::Paused : Status::Playing;
        return winrt::make<TestInfo>(status).as<PlaybackInfo>();
    }
    static Operation Fetch(Mode kind) {
        co_await winrt::resume_background();
        if (kind == Mode::NoResult) co_return nullptr;
        co_return winrt::make<TestProperties>().as<Properties>();
    }
    Operation TryGetMediaPropertiesAsync() {
        ++reads;
        if (mode == Mode::NoOperation) return nullptr;
        return Fetch(mode);
    }
    Timeline GetTimelineProperties() { return nullptr; }
    winrt::hstring SourceAppUserModelId() { return {}; }
    winrt::event_token TimelinePropertiesChanged(auto const&) noexcept { return {}; }
    winrt::event_token PlaybackInfoChanged(auto const&) noexcept { return {}; }
    winrt::event_token MediaPropertiesChanged(auto const&) noexcept { return {}; }
    Action TryPlayAsync() { return nullptr; }
    Action TryPauseAsync() { return nullptr; }
    Action TryStopAsync() { return nullptr; }
    Action TryRecordAsync() { return nullptr; }
    Action TryFastForwardAsync() { return nullptr; }
    Action TryRewindAsync() { return nullptr; }
    Action TrySkipNextAsync() { return nullptr; }
    Action TrySkipPreviousAsync() { return nullptr; }
    Action TryChangeChannelUpAsync() { return nullptr; }
    Action TryChangeChannelDownAsync() { return nullptr; }
    Action TryTogglePlayPauseAsync() { return nullptr; }
    Action TryChangeAutoRepeatModeAsync(winrt::Windows::Media::MediaPlaybackAutoRepeatMode) { return nullptr; }
    Action TryChangePlaybackRateAsync(double) { return nullptr; }
    Action TryChangeShuffleActiveAsync(bool) { return nullptr; }
    Action TryChangePlaybackPositionAsync(int64_t) { return nullptr; }
};

static void WaitForReads(std::shared_ptr<Playback> const& state) {
    const auto until = GetTickCount64() + 5000;
    while (state.use_count() > 1 && GetTickCount64() < until) Sleep(1);
    assert(state.use_count() == 1);
}

// 仅对子进程模拟故障。子进程和正式程序使用同一套管道和通知事件。
static int FakeWorker(HANDLE changed) {
    using namespace media_bridge;
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD flags = 0;
    if (!GetHandleInformation(changed, &flags) || !(flags & HANDLE_FLAG_INHERIT)) return 3;
    MediaInfo m;
    m.has = m.playing = true;
    m.title = L"测试 \U0001F3B5"; m.artist = std::to_wstring(GetCurrentProcessId());
    m.art = { 640, 200, vector<uint32_t>(640 * 200, 0xff00abcd) };
    m.pos = 14.25; m.len = 250; m.at = GetTickCount64();
    SetEvent(changed);
    wstring cmd;
    while (ReadCommand(in, cmd)) {
        if (cmd == L"snapshot") {
            if (m.title == L"partial") {
                Header header{ version, 1, 0, 0, 640, 200, 0, 0, 0 };
                Write(out, &header, sizeof header);
                Write(out, m.art.px.data(), 37);
                return 4;
            }
            if (!WriteSnapshot(out, m)) return 5;
            continue;
        }
        if (cmd == L"exit") {
            if (!Write(out, &ack, sizeof ack)) return 7;
            Sleep(80);  // 父端已收到应答，模拟系统媒体回调在空闲期间异常退出
            return 6;
        }
        if (cmd == L"stall") Sleep(15000);
        m.title = cmd;
        if (!Write(out, &ack, sizeof ack)) return 7;
        SetEvent(changed);
    }
    return 0;
}

static MediaInfo WaitTitle(const wchar_t* title, DWORD limit = 7000) {
    auto until = GetTickCount64() + limit;
    for (;;) {
        auto m = g_sound.Media();
        if (m.title == title) return m;
        assert(GetTickCount64() < until);
        Sleep(5);
    }
}

static void TestIsolation(const wchar_t* failure) {
    mediaClient = std::make_unique<media_bridge::Client>(nullptr, 0);
    auto first = WaitTitle(L"测试 \U0001F3B5");
    assert(first.has && first.playing && first.pos == 14.25 && first.len == 250);
    assert(first.art.w == 640 && first.art.h == 200 && first.art.px.size() == 128000);
    assert(first.art.px.back() == 0xff00abcd);
    g_sound.Command(-1); WaitTitle(L"prev");
    g_sound.Command(0); WaitTitle(L"toggle");
    g_sound.Command(1); WaitTitle(L"next");
    g_sound.Seek(1.25); WaitTitle(L"seek 12500000");
    g_sound.Refresh(); WaitTitle(L"refresh");
    mediaClient->Send(failure);
    if (wstring(failure) == L"stall") {
        Sleep(80);
        auto start = GetTickCount64();
        g_sound.Command(0); g_sound.Refresh();
        assert(g_sound.Media().title == L"refresh" && GetTickCount64() - start < 500);
    }
    auto empty = WaitTitle(L"");
    assert(!empty.has && empty.art.px.empty());
    g_sound.Command(1); // 恢复期间不向下一次会话重放
    auto second = WaitTitle(L"测试 \U0001F3B5");
    assert(second.artist != first.artist && second.art.px == first.art.px);
    g_sound.Command(0); WaitTitle(L"toggle");
    g_sound.Close();
    assert(!g_sound.Media().has);
}

// 可选实机验证，只请求当前状态；不播放、不切歌、不输出媒体内容。
static void LiveSnapshot() {
    SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
    winrt::handle changed{ CreateEventW(&sa, FALSE, FALSE, nullptr) };
    iconhelper::Child child;
    assert(changed && child.Start(L"--live-worker", {}, changed.get()));
    for (int i = 0; i < 3; ++i) {
        DWORD reply = 0;
        if (i) assert(child.Request(L"refresh", &reply, sizeof reply, 2000) && reply == media_bridge::ack);
        assert(WaitForSingleObject(changed.get(), 12000) == WAIT_OBJECT_0);
        MediaInfo current;
        assert(media_bridge::ReadSnapshot(child, current));
    }
    std::puts("Live read-only media snapshots x3 passed");
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 3) {
        auto changed = reinterpret_cast<HANDLE>(_wcstoui64(argv[2], nullptr, 10));
        if (wstring(argv[1]) == L"--media") return FakeWorker(changed);
        if (wstring(argv[1]) == L"--live-worker") return Sound::ServeMedia(changed);
    }
    if (argc == 2 && wstring(argv[1]) == L"--live") { LiveSnapshot(); return 0; }
    winrt::init_apartment();
    auto state = std::make_shared<Playback>();
    auto fake = winrt::make_self<TestSession>();
    assert(StatusOf(state->session) == Status::Closed);
    state->session = fake.as<Session>();
    assert(state->session && !state->session.GetPlaybackInfo());
    assert(StatusOf(state->session) == Status::Closed);
    assert(Decode(nullptr).px.empty());
    for (auto mode : { Mode::Playing, Mode::NoInfo, Mode::Error, Mode::Stopped,
                       Mode::NoOperation, Mode::NoResult, Mode::Paused, Mode::Playing }) {
        fake->mode = mode;
        const auto before = fake->reads.load();
        state->media.has = true;
        state->media.title = L"Old";
        Read(state);
        WaitForReads(state);
        std::lock_guard g(state->lock);
        const bool valid = mode == Mode::Playing || mode == Mode::Paused;
        const bool skip = mode == Mode::NoInfo || mode == Mode::Error || mode == Mode::Stopped;
        assert(fake->reads == before + (skip ? 0 : 1));
        assert(state->media.has == valid);
        assert(state->media.playing == (mode == Mode::Playing));
        assert(state->media.title == (valid ? L"Test" : L""));
        assert(state->media.len == 0 && state->media.art.px.empty());
    }
    fake->mode = Mode::NoInfo;
    for (int i = 0; i < 1000; ++i) Read(state);
    WaitForReads(state);
    assert(!state->media.has && state->media.title.empty());
    state->requests.closed = true;
    state->media.title = L"Closed";
    Read(state);
    assert(state->media.title == L"Closed");
    std::puts("Media tests passed: null playback info x1000, errors, missing properties/timeline/art, resume and close");
    media_bridge::Header bad{ media_bridge::version, 1, 0, 0, UINT_MAX, UINT_MAX, 0, 0, 0 };
    assert(!bad.Valid());
    bad.width = bad.height = 0;
    bad.title = UINT_MAX;
    assert(!bad.Valid());
    for (auto failure : { L"exit", L"partial", L"stall" }) TestIsolation(failure);
    std::puts("Media isolation passed: commands, UTF-16, 512KB cover, process exit, partial reply, stall, restart, shutdown");
    return 0;
}
