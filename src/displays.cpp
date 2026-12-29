// 认屏幕，以及按“宿舍 / 外出”记住窗口位置。
#include "common.h"
#include <shellscalingapi.h>
#include <cstdio>

vector<MonitorInfo> QueryMonitors() {
    vector<MonitorInfo> out;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(m, &mi)) {
            MonitorInfo x;
            x.handle = m;
            x.rc = mi.rcMonitor;
            x.device = mi.szDevice;
            x.id = mi.szDevice;
            x.primary = mi.dwFlags & MONITORINFOF_PRIMARY;
            UINT dx = 96, dy = 96;
            GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy);
            x.dpi = dx;
            ((vector<MonitorInfo>*)lp)->push_back(x);
        }
        return TRUE;
    }, (LPARAM)&out);

    vector<DISPLAYCONFIG_PATH_INFO> paths;
    vector<DISPLAYCONFIG_MODE_INFO> modes;
    LONG r;
    do {
        UINT32 np = 0, nm = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm)) return out;
        paths.resize(np); modes.resize(nm);
        r = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr);
        paths.resize(np);
    } while (r == ERROR_INSUFFICIENT_BUFFER);
    if (r) return out;

    for (auto& p : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof src, p.sourceInfo.adapterId, p.sourceInfo.id };
        DISPLAYCONFIG_TARGET_DEVICE_NAME t{};
        t.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof t, p.targetInfo.adapterId, p.targetInfo.id };
        if (DisplayConfigGetDeviceInfo(&src.header) || DisplayConfigGetDeviceInfo(&t.header)) continue;
        for (auto& m : out) {
            if (m.device != src.viewGdiDeviceName) continue;
            wchar_t id[160];
            swprintf_s(id, L"%04X-%04X-%s", t.edidManufactureId, t.edidProductCodeId, t.monitorFriendlyDeviceName);
            m.id = id;
            m.name = t.monitorFriendlyDeviceName;
            auto o = (UINT)t.outputTechnology;
            m.internal = o == (UINT)DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL
                || o == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS
                || o == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED
                || o == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
            m.isVirtual = o == 17 /* 虚拟显示器 */;
        }
    }
    return out;
}

struct Saved { DWORD pid; WINDOWPLACEMENT wp; };
static std::map<wstring, std::map<HWND, Saved>> s_scenes;

void SnapshotWindows(const wstring& scene) {
    auto& m = s_scenes[scene];
    std::map<HWND, Saved> now;
    for (HWND h : AppWindows()) {
        Saved s{};
        s.wp.length = sizeof s.wp;
        GetWindowThreadProcessId(h, &s.pid);
        if (GetWindowPlacement(h, &s.wp)) now[h] = s;
    }
    m = std::move(now);
}

void RestoreWindows(const wstring& scene) {
    auto it = s_scenes.find(scene);
    if (it == s_scenes.end()) return;
    HWND fg = GetForegroundWindow();
    for (auto& [h, s] : it->second) {
        DWORD pid = 0;
        if (!IsWindow(h) || !GetWindowThreadProcessId(h, &pid) || pid != s.pid) continue;
        WINDOWPLACEMENT cur{ sizeof cur };
        if (!GetWindowPlacement(h, &cur)) continue;
        if (cur.showCmd == s.wp.showCmd && EqualRect(&cur.rcNormalPosition, &s.wp.rcNormalPosition)) continue;
        if (cur.showCmd == SW_SHOWMINIMIZED && s.wp.showCmd != SW_SHOWMINIMIZED) continue;   // 之后被手动最小化的不要弹出来
        WINDOWPLACEMENT wp = s.wp;
        wp.flags |= WPF_ASYNCWINDOWPLACEMENT;
        if (wp.showCmd == SW_SHOWMINIMIZED) wp.showCmd = SW_SHOWMINNOACTIVE;
        else if (wp.showCmd == SW_SHOWMAXIMIZED) {     // 先放回那块屏幕，再最大化
            wp.showCmd = SW_SHOWNOACTIVATE;
            SetWindowPlacement(h, &wp);
            wp.showCmd = SW_SHOWMAXIMIZED;
        } else wp.showCmd = SW_SHOWNOACTIVATE;
        SetWindowPlacement(h, &wp);
    }
    if (fg && IsWindow(fg)) SetForegroundWindow(fg);
}

// 拔掉显示器后，如果还有窗口留在看不见的地方，就挪回来。
void RescueWindows() {
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
    for (HWND h : AppWindows()) {
        if (IsIconic(h) || MonitorFromWindow(h, MONITOR_DEFAULTTONULL)) continue;
        RECT r;
        GetWindowRect(h, &r);
        int w = std::min(r.right - r.left, mi.rcWork.right - mi.rcWork.left);
        int hh = std::min(r.bottom - r.top, mi.rcWork.bottom - mi.rcWork.top);
        SetWindowPos(h, nullptr, mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2,
            mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - hh) / 2, w, hh,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
}
