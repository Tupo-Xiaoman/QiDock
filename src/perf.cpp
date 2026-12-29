// 电脑状态：处理器、显卡、内存、网速、电量。全部问系统要现成的累计值，一次只花零点几毫秒。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include "widgets.h"
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <winternl.h>
#include <d3dkmthk.h>

static vector<std::pair<LUID, UINT>> Adapters() {            // 每块显卡和它的引擎数量
    vector<std::pair<LUID, UINT>> v;
    D3DKMT_ENUMADAPTERS2 e{};
    D3DKMT_ADAPTERINFO inf[16]{};
    e.NumAdapters = 16; e.pAdapters = inf;
    if (D3DKMTEnumAdapters2(&e) < 0) return v;
    for (UINT i = 0; i < e.NumAdapters; i++) {
        D3DKMT_QUERYSTATISTICS q{};
        q.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
        q.AdapterLuid = inf[i].AdapterLuid;
        if (D3DKMTQueryStatistics(&q) >= 0) v.push_back({ inf[i].AdapterLuid, std::min<UINT>(q.QueryResult.AdapterInformation.NodeCount, 64) });
        D3DKMT_CLOSEADAPTER c{ inf[i].hAdapter };
        D3DKMTCloseAdapter(&c);
    }
    return v;
}

PerfNow ReadPerf() {
    static ULONGLONG idle0, all0, t0;
    static std::map<ULONGLONG, logic::NetworkTotals> adapters;
    static vector<LONGLONG> run0;
    static auto cards = Adapters();
    PerfNow r;
    LARGE_INTEGER f, q;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q);
    ULONGLONG now = (ULONGLONG)((double)q.QuadPart / f.QuadPart * 1e7);
    double dt = t0 ? (double)(now - t0) : 0;
    t0 = now;
    auto U = [](FILETIME t) { return (ULONGLONG)t.dwHighDateTime << 32 | t.dwLowDateTime; };
    FILETIME i{}, k{}, u{};
    if (GetSystemTimes(&i, &k, &u)) {
        ULONGLONG all = U(k) + U(u);
        if (all0 && all > all0 && U(i) >= idle0)
            r.cpu = std::clamp(1 - (float)(U(i) - idle0) / (all - all0), 0.f, 1.f);
        idle0 = U(i); all0 = all;
    }

    size_t n = 0;
    for (auto& [id, nodes] : cards) for (UINT j = 0; j < nodes; j++, n++) {
        D3DKMT_QUERYSTATISTICS s{};
        s.Type = D3DKMT_QUERYSTATISTICS_NODE;
        s.AdapterLuid = id;
        s.QueryNode.NodeId = j;
        LONGLONG t = D3DKMTQueryStatistics(&s) >= 0 ? s.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart : -1;
        if (run0.size() <= n) run0.push_back(-1);
        r.gpu = std::max(r.gpu, logic::EngineLoad(run0[n], t, dt));
    }

    MEMORYSTATUSEX m{ sizeof m };
    GlobalMemoryStatusEx(&m);
    r.mem = m.dwMemoryLoad / 100.f;
    r.memAll = m.ullTotalPhys / 1073741824.f; r.memUsed = r.memAll - m.ullAvailPhys / 1073741824.f;

    PMIB_IF_TABLE2 tb;
    // 分别比较同一块网卡的累计值，插拔网线或 Wi-Fi 重连时不会把历史流量显示成瞬时网速。
    std::map<ULONGLONG, logic::NetworkTotals> current;
    logic::NetworkTotals traffic;
    if (GetIfTable2(&tb) == NO_ERROR) {
        for (ULONG j = 0; j < tb->NumEntries; j++) {
            auto& e = tb->Table[j];
            if (!e.InterfaceAndOperStatusFlags.HardwareInterface || e.InterfaceAndOperStatusFlags.FilterInterface || e.OperStatus != IfOperStatusUp) continue;
            auto key = e.InterfaceLuid.Value;
            auto& sample = current[key];
            sample = { e.InOctets, e.OutOctets };
            if (auto old = adapters.find(key); old != adapters.end()) logic::AddTraffic(traffic, old->second, sample);
        }
        FreeMibTable(tb);
    }
    if (dt > 0) { r.down = traffic.down / dt * 1e7; r.up = traffic.up / dt * 1e7; }
    adapters.swap(current);

    SYSTEM_POWER_STATUS b{};
    GetSystemPowerStatus(&b);
    if (!(b.BatteryFlag & 128) && b.BatteryLifePercent <= 100) r.battery = b.BatteryLifePercent;
    r.charging = b.ACLineStatus == 1;
    return r;
}

// ---- 网络：右下角的图标用。联网状态变了系统会通知，平时不问 ----
#include <wlanapi.h>
int NetState() {
    NL_NETWORK_CONNECTIVITY_HINT c{};
    if (GetNetworkConnectivityHint(&c) == NO_ERROR && c.ConnectivityLevel == NetworkConnectivityLevelHintNone) return 0;
    bool wire = false, air = false;
    PMIB_IF_TABLE2 tb;
    if (GetIfTable2(&tb) == NO_ERROR) {
        for (ULONG j = 0; j < tb->NumEntries; j++) {
            auto& e = tb->Table[j];
            if (!e.InterfaceAndOperStatusFlags.HardwareInterface || e.InterfaceAndOperStatusFlags.FilterInterface || e.OperStatus != IfOperStatusUp || e.MediaConnectState != MediaConnectStateConnected) continue;
            (e.Type == IF_TYPE_IEEE80211 ? air : wire) |= e.Type == IF_TYPE_IEEE80211 || e.Type == IF_TYPE_ETHERNET_CSMACD;
        }
        FreeMibTable(tb);
    }
    if (wire || !air) return 1;
    int bars = 4;
    HMODULE d = LoadLibraryW(L"wlanapi.dll");              // 用完就放掉，不留在内存里
    if (!d) return 5;
    auto open = (decltype(&WlanOpenHandle))GetProcAddress(d, "WlanOpenHandle"); auto close = (decltype(&WlanCloseHandle))GetProcAddress(d, "WlanCloseHandle");
    auto list = (decltype(&WlanEnumInterfaces))GetProcAddress(d, "WlanEnumInterfaces"); auto ask = (decltype(&WlanQueryInterface))GetProcAddress(d, "WlanQueryInterface");
    auto drop = (decltype(&WlanFreeMemory))GetProcAddress(d, "WlanFreeMemory");
    HANDLE h; DWORD v;
    if (open && close && list && ask && drop && open(2, nullptr, &v, &h) == ERROR_SUCCESS) {
        WLAN_INTERFACE_INFO_LIST* l = nullptr;
        if (list(h, nullptr, &l) == ERROR_SUCCESS) {
            for (DWORD i = 0; i < l->dwNumberOfItems; i++) {
                WLAN_CONNECTION_ATTRIBUTES* a = nullptr; DWORD n = 0;
                if (ask(h, &l->InterfaceInfo[i].InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &n, (void**)&a, nullptr) != ERROR_SUCCESS) continue;
                bars = std::clamp((int)a->wlanAssociationAttributes.wlanSignalQuality / 25 + 1, 1, 4);
                drop(a);
            }
            drop(l);
        }
        close(h, nullptr);
    }
    FreeLibrary(d);
    return 1 + bars;
}
struct NetEye { HWND h; UINT msg; HANDLE n; };
void NetWatch(HWND h, UINT msg, void** out) {
    auto* e = new NetEye{ h, msg, nullptr };
    NotifyNetworkConnectivityHintChange([](void* c, NL_NETWORK_CONNECTIVITY_HINT) { auto* e = (NetEye*)c; PostMessageW(e->h, e->msg, 0, 0); }, e, FALSE, &e->n);
    *out = e;
}
void NetUnwatch(void* p) { auto* e = (NetEye*)p; if (!e) return; if (e->n) CancelMibChangeNotify2(e->n); delete e; }
