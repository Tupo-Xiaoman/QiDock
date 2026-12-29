// 找出正在运行的软件、启动和切换窗口。
#include "common.h"
#include <appmodel.h>
#include <dwmapi.h>
#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winrt/base.h>
#include <thread>

wstring WindowTitle(HWND h) {
    wchar_t t[256]{};
    GetWindowTextW(h, t, 256);
    return t;
}
RECT FrameRect(HWND h) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
    return r;
}

bool IsAppWindow(HWND h) {
    if (!IsWindowVisible(h)) return false;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    if (!(ex & WS_EX_APPWINDOW) && (GetWindow(h, GW_OWNER) || (ex & WS_EX_NOACTIVATE))) return false;
    DWORD cloaked = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked || !GetWindowTextLengthW(h)) return false;
    wchar_t c[64]{};
    GetClassNameW(h, c, 64);
    for (auto x : { L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Windows.UI.Core.CoreWindow" })
        if (!wcscmp(c, x)) return false;
    DWORD pid = 0;
    return GetWindowThreadProcessId(h, &pid) && pid != GetCurrentProcessId();
}

vector<HWND> AppWindows() {
    vector<HWND> v;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        if (IsAppWindow(h)) ((vector<HWND>*)lp)->push_back(h);
        return TRUE;
    }, (LPARAM)&v);
    return v;
}

static wstring WindowAumid(HWND h) {
    winrt::com_ptr<IPropertyStore> ps;
    wstring r;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(ps.put())))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_AppUserModel_ID, &v)) && v.vt == VT_LPWSTR) r = v.pwszVal;
        PropVariantClear(&v);
    }
    return r;
}

AppInfo AppOfWindow(HWND h) {
    AppInfo a;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return a;
    wchar_t b[1024];
    DWORD n = 1024;
    if (QueryFullProcessImageNameW(p, 0, b, &n)) a.exe = b;
    UINT32 len = 1024;
    if (GetApplicationUserModelId(p, &len, b) == ERROR_SUCCESS) a.aumid = b;
    CloseHandle(p);
    a.key = logic::Lower(a.exe);
    if (a.key.ends_with(L"\\applicationframehost.exe")) a.aumid = WindowAumid(h);
    if (!a.aumid.empty()) a.key = logic::Lower(a.aumid);
    return a;
}

wstring AppName(const AppInfo& a) {
    if (!a.aumid.empty()) {
        winrt::com_ptr<IShellItem> si;
        LPWSTR s = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + a.aumid).c_str(), nullptr, IID_PPV_ARGS(si.put())))
            && SUCCEEDED(si->GetDisplayName(SIGDN_NORMALDISPLAY, &s))) {
            wstring r = s;
            CoTaskMemFree(s);
            return r;
        }
    }
    DWORD z, n = GetFileVersionInfoSizeW(a.exe.c_str(), &z);
    if (n) {
        vector<BYTE> d(n);
        struct { WORD lang, cp; } *tr;
        UINT l;
        if (GetFileVersionInfoW(a.exe.c_str(), 0, n, d.data())
            && VerQueryValueW(d.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &l) && l >= 4) {
            wchar_t q[80];
            swprintf_s(q, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->lang, tr->cp);
            wchar_t* s;
            if (VerQueryValueW(d.data(), q, (void**)&s, &l) && l > 1 && *s) return s;
        }
    }
    auto p = a.exe.rfind(L'\\');
    auto f = p == wstring::npos ? a.exe : a.exe.substr(p + 1);
    return f.substr(0, f.rfind(L'.'));
}

void Launch(const AppInfo& a) {
    // 有些软件启动很慢，放到别的线程，不让动画卡住
    std::thread([a] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        wstring file = a.aumid.empty() ? a.exe : L"shell:AppsFolder\\" + a.aumid;
        SHELLEXECUTEINFOW s{ sizeof s };
        s.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        s.lpFile = file.c_str();
        s.lpParameters = a.args.empty() ? nullptr : a.args.c_str();
        s.lpDirectory = a.dir.empty() ? nullptr : a.dir.c_str();
        s.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&s);
        CoUninitialize();
    }).detach();
}

void ActivateWindow(HWND h) {
    if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE);
    if (!SetForegroundWindow(h)) SwitchToThisWindow(h, TRUE);
}

// 第一次运行时，把原任务栏上固定的软件搬过来。
vector<AppInfo> TaskbarPins() {
    vector<AppInfo> out;
    wchar_t ad[MAX_PATH], win[MAX_PATH];
    GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH);
    GetWindowsDirectoryW(win, MAX_PATH);
    wstring dir = wstring(ad) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\";
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"*.lnk").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            winrt::com_ptr<IShellLinkW> l;
            if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(l.put())))) continue;
            if (FAILED(l.as<IPersistFile>()->Load((dir + fd.cFileName).c_str(), STGM_READ))) continue;
            wchar_t b[1024]{};
            AppInfo a;
            l->GetPath(b, 1024, nullptr, 0);
            a.exe = b;
            l->GetArguments(b, 1024);
            a.args = b;
            l->GetWorkingDirectory(b, 1024);
            a.dir = b;
            a.name = fd.cFileName;
            a.name.resize(a.name.size() - 4);
            if (a.exe.empty()) {                // “文件资源管理器”的快捷方式没有路径
                if (a.name != L"File Explorer") continue;
                a.exe = wstring(win) + L"\\explorer.exe";
                a.name = L"文件资源管理器";
            }
            a.key = logic::Lower(a.exe);
            if (a.key.ends_with(L"\\explorer.exe")) out.insert(out.begin(), a);
            else out.push_back(a);
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    return out;
}
