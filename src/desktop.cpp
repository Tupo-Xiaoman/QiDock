// 桌面和收纳盒共用 Windows Shell 注册的 NewMenu。
#include "desktop.h"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlguid.h>
#include <winrt/base.h>

namespace desktop {
namespace {
unsigned active = 0;
struct Interaction {
    Interaction() { ++active; }
    ~Interaction() { --active; }
};
vector<wstring> pending;
wstring pendingEdit;
struct MenuSite : winrt::implements<MenuSite, IServiceProvider, INewMenuClient, winrt::non_agile> {
    bool desktopVisible = false;
    HRESULT STDMETHODCALLTYPE QueryService(REFGUID sid, REFIID iid, void** out) noexcept override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return sid == SID_SNewMenuClient ? QueryInterface(iid, out) : E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE IncludeItems(NMCII_FLAGS* flags) noexcept override {
        if (!flags) return E_POINTER;
        *flags = NMCII_FOLDERS | NMCII_ITEMS;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SelectAndEditItem(PCIDLIST_ABSOLUTE item, NMCSAEI_FLAGS flags) noexcept override {
        if (!item) return E_INVALIDARG;
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetNameFromIDList(item, SIGDN_FILESYSPATH, &path)) && path) {
            // Shell 会先请求选中，再请求编辑，同一路径只转交一次。
            try {
                if (pending.empty() || _wcsicmp(pending.back().c_str(), path)) pending.emplace_back(path);
                if (!desktopVisible && (flags & NMCSAEI_EDIT)) pendingEdit = path;
            } catch (...) { CoTaskMemFree(path); return E_OUTOFMEMORY; }
            CoTaskMemFree(path);
        }
        if (!desktopVisible || !(flags & NMCSAEI_EDIT)) return S_OK;
        return SHOpenFolderAndSelectItems(item, 0, nullptr, OFASI_EDIT | OFASI_OPENDESKTOP);
    }
};
}

bool Busy() { return active != 0; }
wstring TakeEdit() { wstring s; s.swap(pendingEdit); return s; }
vector<wstring> TakeCreated() {
    vector<wstring> result;
    result.swap(pending);
    return result;
}

wstring Directory() {
    PWSTR path = nullptr;
    HRESULT hr = SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &path);
    wstring result = SUCCEEDED(hr) && path ? path : L"";
    CoTaskMemFree(path);
    return result;
}

void OpenFolder(HWND owner) {
    auto dir = Directory();
    if (dir.empty() || (INT_PTR)ShellExecuteW(owner, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        MessageBoxW(owner, L"无法打开 Windows 桌面文件夹。", L"栖 Dock", MB_ICONWARNING);
}

struct NewMenu::State : Interaction {
    HWND owner{};
    HMENU sub{};
    int index = 0;
    wstring dir;
    winrt::com_ptr<IContextMenu> menu;
    winrt::com_ptr<IContextMenu2> menu2;
    winrt::com_ptr<IContextMenu3> menu3;
    winrt::com_ptr<IObjectWithSite> site;
    bool installed = false;
    UINT end = 0;
    ~State() {
        if (installed) RemoveWindowSubclass(owner, Proc, (UINT_PTR)this);
        if (site) site->SetSite(nullptr);
    }
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        auto& s = *reinterpret_cast<State*>(data);
        if ((m == WM_INITMENUPOPUP || m == WM_UNINITMENUPOPUP) && (HMENU)w != s.sub)
            return DefSubclassProc(h, m, w, l);
        if (m == WM_INITMENUPOPUP || m == WM_DRAWITEM || m == WM_MEASUREITEM || m == WM_MENUCHAR || m == WM_UNINITMENUPOPUP) {
            LRESULT result = 0;
            if (s.menu3 && s.menu3->HandleMenuMsg2(m, w, l, &result) == S_OK) return result;
            if (!s.menu3 && s.menu2 && s.menu2->HandleMenuMsg(m, w, l) == S_OK) return 0;
        }
        return DefSubclassProc(h, m, w, l);
    }
};

NewMenu::NewMenu() = default;
NewMenu::~NewMenu() = default;

bool NewMenu::Attach(HWND owner, HMENU parent, const wstring& directory, bool desktopVisible, int position) {
    if (state_ || !owner || !parent || directory.empty()) return false;
    auto s = std::make_unique<State>();
    s->owner = owner;
    s->dir = directory;
    if (FAILED(CoCreateInstance(CLSID_NewMenu, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(s->menu.put())))) return false;
    auto init = s->menu.try_as<IShellExtInit>();
    PIDLIST_ABSOLUTE folder = nullptr;
    if (!init || FAILED(SHParseDisplayName(directory.c_str(), nullptr, &folder, 0, nullptr))) return false;
    HRESULT hr = init->Initialize(folder, nullptr, nullptr);
    CoTaskMemFree(folder);
    if (FAILED(hr)) return false;
    s->site = s->menu.try_as<IObjectWithSite>();
    if (s->site) {
        auto client = winrt::make_self<MenuSite>();
        client->desktopVisible = desktopVisible;
        if (FAILED(s->site->SetSite(static_cast<IServiceProvider*>(client.get())))) return false;
    }
    s->menu2 = s->menu.try_as<IContextMenu2>();
    s->menu3 = s->menu.try_as<IContextMenu3>();
    if (!SetWindowSubclass(owner, State::Proc, (UINT_PTR)s.get(), (DWORD_PTR)s.get())) return false;
    s->installed = true;
    int count = GetMenuItemCount(parent);
    if (count < 0) return false;
    int index = position < 0 ? count : std::min(position, count);
    hr = s->menu->QueryContextMenu(parent, index, first, last, CMF_NORMAL);
    if (FAILED(hr) || !HRESULT_CODE(hr) || GetMenuItemCount(parent) <= count) {
        while (GetMenuItemCount(parent) > count && DeleteMenu(parent, index, MF_BYPOSITION)) {}
        return false;
    }
    s->end = std::min(last + 1, first + (UINT)HRESULT_CODE(hr));
    s->index = index;
    for (int i = index; i < index + GetMenuItemCount(parent) - count; ++i) {
        if (HMENU sub = GetSubMenu(parent, i)) { s->index = i; s->sub = sub; break; }
    }
    if (!s->sub) {
        while (GetMenuItemCount(parent) > count && DeleteMenu(parent, index, MF_BYPOSITION)) {}
        return false;
    }
    state_ = std::move(s);
    return true;
}

bool NewMenu::Invoke(UINT command, POINT screen) {
    if (!state_ || command < first || command >= state_->end) return false;
    auto& s = *state_;
    CMINVOKECOMMANDINFOEX info{ sizeof info };
    info.hwnd = s.owner;
    info.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE;
    info.lpDirectoryW = s.dir.c_str();
    info.lpVerb = MAKEINTRESOURCEA(command - first);
    info.lpVerbW = MAKEINTRESOURCEW(command - first);
    info.nShow = SW_SHOWNORMAL;
    info.ptInvoke = screen;
    HRESULT hr = s.menu->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&info));
    if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED) && hr != E_ABORT) OpenFolder(s.owner);
    return true;
}

// 只用零面积的工具窗口接收菜单焦点和桌面快捷键。卡片输入层一直保持 NOACTIVATE。
static LRESULT CALLBACK OwnerProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    if (m == WM_CLOSE) return 0;
    if (m == WM_CONTEXTMENU || ((m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && GetFocus() == h &&
        (m == WM_KEYDOWN || (w == VK_RETURN && GetKeyState(VK_MENU) < 0) || (w == VK_F10 && GetKeyState(VK_SHIFT) < 0)))) {
        if (!Busy() && (m == WM_CONTEXTMENU || !(l & (1L << 30)) || (w >= VK_LEFT && w <= VK_DOWN)))
            SendMessageW((HWND)GetWindowLongPtrW(h, GWLP_USERDATA), key, m == WM_CONTEXTMENU ? VK_APPS : w, l);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

HWND CreateMenuOwner(HWND notify) {
    WNDCLASSW c{};
    c.lpfnWndProc = OwnerProc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"QiShellMenuOwner";
    if (!RegisterClassW(&c) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;
    return CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, c.lpszClassName,
        L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, notify);
}

void Activate(HWND owner) {
    if (!owner) return;
    if (!IsWindowVisible(owner)) ShowWindow(owner, SW_SHOWNOACTIVATE);
    SetForegroundWindow(owner);
    SetFocus(owner);
}

UINT NewMenu::FolderCommand() const {
    if (!state_) return 0;
    auto& s = *state_;
    SendMessageW(s.owner, WM_INITMENUPOPUP, (WPARAM)s.sub, MAKELPARAM(s.index, 0));
    UINT folder = 0;
    for (int i = 0; i < GetMenuItemCount(s.sub); ++i) {
        UINT id = GetMenuItemID(s.sub, i);
        if (id < first || id >= s.end) continue;
        char verb[80]{};
        if (SUCCEEDED(s.menu->GetCommandString(id - first, GCS_VERBA, nullptr, verb, sizeof verb)) &&
            !_stricmp(verb, "NewFolder")) { folder = id; break; }
    }
    SendMessageW(s.owner, WM_UNINITMENUPOPUP, (WPARAM)s.sub, 0);
    return folder;
}

// 让 Shell 构建桌面的原生上下文菜单。资源管理器的桌面图标列表隐藏时，
// 将其中的 New 处理器绑定到真实桌面目录，避免将创建请求发给不可见的列表。
namespace {
struct ShellBackground {
    static constexpr UINT first = 1000;
    HWND owner{};
    winrt::com_ptr<IContextMenu> shell;
    winrt::com_ptr<IContextMenu2> menu2;
    winrt::com_ptr<IContextMenu3> menu3;
    UINT end = 0;
    bool installed = false;
    ~ShellBackground() {
        if (installed) RemoveWindowSubclass(owner, Proc, (UINT_PTR)this);
    }
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        auto& s = *reinterpret_cast<ShellBackground*>(data);
        if (m == WM_INITMENUPOPUP || m == WM_DRAWITEM || m == WM_MEASUREITEM || m == WM_MENUCHAR || m == WM_UNINITMENUPOPUP) {
            LRESULT result = 0;
            if (s.menu3 && s.menu3->HandleMenuMsg2(m, w, l, &result) == S_OK) return result;
            if (!s.menu3 && s.menu2 && s.menu2->HandleMenuMsg(m, w, l) == S_OK) return 0;
        }
        return DefSubclassProc(h, m, w, l);
    }
    int Attach(HWND h, HMENU popup, UINT flags = CMF_NORMAL) {
        owner = h;
        if (!shell) {
            winrt::com_ptr<IShellFolder> desktopFolder;
            if (FAILED(SHGetDesktopFolder(desktopFolder.put())) ||
                FAILED(desktopFolder->CreateViewObject(h, IID_PPV_ARGS(shell.put()))) || !shell) return -1;
        }
        menu2 = shell.try_as<IContextMenu2>();
        menu3 = shell.try_as<IContextMenu3>();
        installed = SetWindowSubclass(owner, Proc, (UINT_PTR)this, (DWORD_PTR)this) != FALSE;
        if (!installed) return -1;
        HRESULT hr = shell->QueryContextMenu(popup, 0, first, 0x6fff, flags);
        if (FAILED(hr)) return -1;
        end = first + (UINT)HRESULT_CODE(hr);
        for (int i = 0; i < GetMenuItemCount(popup); ++i) {
            MENUITEMINFOW info{ sizeof info };
            info.fMask = MIIM_ID | MIIM_SUBMENU;
            if (!GetMenuItemInfoW(popup, i, TRUE, &info) || !info.hSubMenu ||
                info.wID < first || info.wID >= end) continue;
            char verb[80]{};
            if (SUCCEEDED(shell->GetCommandString(info.wID-first, GCS_VERBA, nullptr, verb, sizeof verb))
                && !_stricmp(verb, "New")) return i;
        }
        return -1;
    }
    HRESULT Invoke(UINT id, POINT at, const wstring& dir) {
        if (!shell || id < first || id >= end) return E_INVALIDARG;
        CMINVOKECOMMANDINFOEX info{ sizeof info };
        info.hwnd = owner;
        info.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE;
        info.lpDirectoryW = dir.c_str();
        info.lpVerb = MAKEINTRESOURCEA(id - first);
        info.lpVerbW = MAKEINTRESOURCEW(id - first);
        info.nShow = SW_SHOWNORMAL;
        info.ptInvoke = at;
        return shell->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&info));
    }
};
}

// 文件的菜单、剪贴板与拖放共用 Shell 选择集，保留文件类型自己的处理程序。
static winrt::com_ptr<IShellItemArray> Selection(const vector<wstring>& paths) {
    vector<PCIDLIST_ABSOLUTE> ids;
    winrt::com_ptr<IShellItemArray> items;
    for (const auto& path : paths) {
        PIDLIST_ABSOLUTE id = nullptr;
        if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr))) break;
        ids.push_back(id);
    }
    if (!ids.empty() && ids.size() == paths.size())
        SHCreateShellItemArrayFromIDLists((UINT)ids.size(), ids.data(), items.put());
    for (auto id : ids) CoTaskMemFree((void*)id);
    return items;
}
// 盒子和空白处始终使用同一个文件菜单。Shell 提供打开方式、发送到、应用扩展等命令，
// 需要宿主窗口的改名和回收操作回到 QiDock 处理。使用规范动词，不依赖系统语言。
static std::string Canonical(IContextMenu* menu, UINT offset) {
    char verb[128]{};
    if (SUCCEEDED(menu->GetCommandString(offset, GCS_VERBA, nullptr, verb, sizeof verb)) && *verb) return verb;
    wchar_t wide[128]{};
    if (SUCCEEDED(menu->GetCommandString(offset, GCS_VERBW, nullptr, (char*)wide, 128)))
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, verb, sizeof verb, nullptr, nullptr);
    return verb;
}
Action FileCommand(HWND owner, const vector<wstring>& paths, POINT at, const char* verb, int* box, int source) {
    if (Busy() || !owner || paths.empty()) return Action::Failed;
    const bool boxed = source >= 0, single = paths.size() == 1;
    const bool local = std::all_of(paths.begin(), paths.end(), DesktopPath);
    if (verb && !_stricmp(verb, "delete")) return local ? Action::Recycle : Action::Failed;
    if (verb && !_stricmp(verb, "rename")) return local ? Action::Rename : Action::Failed;
    Interaction lock;
    auto items = Selection(paths);
    ShellBackground menu;
    auto popup = CreatePopupMenu();
    if (!popup) return Action::Failed;
    if (items && SUCCEEDED(items->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(menu.shell.put())))) {
        UINT flags = single && local ? CMF_CANRENAME : CMF_NORMAL;
        if (!verb && GetKeyState(VK_SHIFT) < 0) flags |= CMF_EXTENDEDVERBS;
        menu.Attach(owner, popup, flags);
    }
    if (!menu.end) {
        DestroyMenu(popup);
        if (verb || !(popup = CreatePopupMenu())) return Action::Failed;
    }
    // 1..999 为收纳盒，Shell 使用 1000..0x6fff。其余命令只在本次选中项上执行。
    enum : UINT { Recycle = 0x7000, RenameItem, Locate, Return, Detach, Open };
    UINT id = 0, renameId = 0, deleteId = 0;
    bool hasLocate = false;
    vector<int> ids;
    for (int i = GetMenuItemCount(popup) - 1; i >= 0; --i) {
        UINT n = GetMenuItemID(popup, i);
        if (n < menu.first || n >= menu.end) continue;
        auto token = Canonical(menu.shell.get(), n - menu.first);
        if (verb) {
            if (!_stricmp(token.c_str(), verb)) { id = n; break; }
            continue;
        }
        if (!_stricmp(token.c_str(), "rename")) {
            if (!local) DeleteMenu(popup, i, MF_BYPOSITION);
            else {
                renameId = n;
                ModifyMenuW(popup, i, MF_BYPOSITION | MF_STRING, n, L"重命名(&M)\tF2");
            }
        } else if (!_stricmp(token.c_str(), "delete")) {
            if (!local) DeleteMenu(popup, i, MF_BYPOSITION);
            else {
                deleteId = n;
                if (boxed) {
                    auto name = logic::Lower(paths.front());
                    bool shortcut = single && !(GetFileAttributesW(paths.front().c_str()) & FILE_ATTRIBUTE_DIRECTORY) &&
                        (name.ends_with(L".lnk") || name.ends_with(L".url"));
                    ModifyMenuW(popup, i, MF_BYPOSITION | MF_STRING, n,
                        shortcut ? L"删除快捷方式（移到回收站）(&D)\tDel" : L"删除（移到回收站）(&D)\tDel");
                }
            }
        } else if (!_stricmp(token.c_str(), "opencontaining")) hasLocate = true;
    }
    if (!verb) {
        if (!menu.end) AppendMenuW(popup, MF_STRING, Open, L"打开(&O)");
        if (local && !renameId) AppendMenuW(popup, MF_STRING, RenameItem, L"重命名(&M)\tF2");
        if (local && !deleteId) AppendMenuW(popup, MF_STRING, Recycle, L"删除（移到回收站）(&D)\tDel");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        if (single && !hasLocate) AppendMenuW(popup, MF_STRING, Locate, L"打开所在的位置");
        if (box && !g_cfg.boxes.empty()) {
            HMENU sub = CreatePopupMenu();
            for (auto& b : g_cfg.boxes) {
                if (ids.size() + 1 >= menu.first) break;
                ids.push_back(b.id);
                AppendMenuW(sub, MF_STRING | (b.id == source ? MF_CHECKED : 0), ids.size(), b.name.c_str());
            }
            AppendMenuW(popup, MF_POPUP, (UINT_PTR)sub, boxed ? L"放到别的盒子" : L"放入收纳盒");
        }
        if (boxed && local) AppendMenuW(popup, MF_STRING, Return, L"放回 QiDock 桌面");
        if (boxed && !local && std::none_of(paths.begin(), paths.end(), DesktopPath))
            AppendMenuW(popup, MF_STRING, Detach, L"从盒子里拿掉（不删文件）");
        id = TrackPopupMenuEx(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, owner, nullptr);
        PostMessageW(owner, WM_NULL, 0, 0);
    }
    Action result = Action::Done;
    if (!id) result = verb ? Action::Failed : Action::Done;
    else if (id == Recycle || id == deleteId) result = local ? Action::Recycle : Action::Failed;
    else if (id == RenameItem || id == renameId) result = Action::Rename;
    else if (id == Open) result = Action::Open;
    else if (id == Locate) result = Action::Locate;
    else if (id == Return) result = Action::Return;
    else if (id == Detach) result = Action::Detach;
    else if (id <= ids.size() && box) {
        *box = ids[id - 1]; result = Action::Collect;
    } else if (id >= menu.first && id < menu.end) {
        auto token = Canonical(menu.shell.get(), id - menu.first);
        if (!_stricmp(token.c_str(), "rename")) result = Action::Rename;
        else if (!_stricmp(token.c_str(), "delete")) result = local ? Action::Recycle : Action::Failed;
        else {
            HRESULT hr = menu.Invoke(id, at, paths.front().substr(0, paths.front().rfind(L'\\')));
            if (FAILED(hr) && hr != E_ABORT && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED)) result = Action::Failed;
        }
    }
    DestroyMenu(popup);
    return result;
}

// 在原文件夹内使用 Windows 的重命名操作，包含资源管理器的权限处理和撤销记录。
HRESULT RenameGroup(HWND owner, const vector<wstring>& paths, const wstring& base) {
    if (!owner || Busy() || paths.empty() || !ValidName(base)) return E_INVALIDARG;
    Interaction lock;
    winrt::com_ptr<IFileOperation> op;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(op.put()));
    if (SUCCEEDED(hr)) hr = op->SetOwnerWindow(owner);
    if (SUCCEEDED(hr)) hr = op->SetOperationFlags(FOFX_ADDUNDORECORD);
    if (FAILED(hr)) return hr;
    vector<wstring> targets;
    wstring preview;
    for (const auto& path : paths) {
        if (!DesktopPath(path)) return E_INVALIDARG;
        auto attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) return HRESULT_FROM_WIN32(GetLastError());
        auto leaf = path.substr(path.rfind(L'\\') + 1), name = base;
        if (paths.size() > 1) {
            name += L" (" + std::to_wstring(targets.size() + 1) + L")";
            const auto dot = leaf.rfind(L'.');
            if (!(attr & FILE_ATTRIBUTE_DIRECTORY) && dot && dot != wstring::npos) name += leaf.substr(dot);
            if (!ValidName(name)) return E_INVALIDARG;
            if (targets.size() < 5) preview += L"\n" + leaf + L"  →  " + name;
        }
        auto target = path.substr(0, path.rfind(L'\\') + 1) + name;
        if (_wcsicmp(target.c_str(), path.c_str()) && GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES)
            return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        targets.push_back(target);
        if (leaf == name) continue;
        winrt::com_ptr<IShellItem> item;
        hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.put()));
        if (SUCCEEDED(hr)) hr = op->RenameItem(item.get(), name.c_str(), nullptr);
        if (FAILED(hr)) return hr;
    }
    if (paths.size() > 1) {
        auto msg = L"要按以下方式重命名 " + std::to_wstring(paths.size()) + L" 个项目吗？\n" + preview;
        if (paths.size() > 5) msg += L"\n…";
        if (MessageBoxW(owner, msg.c_str(), L"批量重命名", MB_ICONQUESTION | MB_OKCANCEL | MB_DEFBUTTON2) != IDOK) return E_ABORT;
    }
    hr = op->PerformOperations();
    BOOL aborted = FALSE;
    if (SUCCEEDED(hr)) hr = op->GetAnyOperationsAborted(&aborted);
    if (FAILED(hr)) return hr;
    if (aborted) return E_ABORT;
    for (auto& target : targets) if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES) return E_FAIL;
    return S_OK;
}
HRESULT Rename(HWND owner, const wstring& path, const wstring& name) {
    return RenameGroup(owner, { path }, name);
}

// 只接受真实桌面目录的直接子项。重解析点和快捷方式均按入口本身处理。
// 确认期间可能有别的程序将同名文件替换掉，执行前再核对一次文件身份。
namespace {
struct RecycleEntry {
    DWORD volume, high, low;
    bool operator==(const RecycleEntry&) const = default;
};
bool ReadEntry(const wstring& path, RecycleEntry& id) {
    if (!DesktopPath(path) || !ValidName(path.substr(path.rfind(L'\\') + 1))) return false;
    winrt::file_handle file{ CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr) };
    BY_HANDLE_FILE_INFORMATION info{};
    if (!file || !GetFileInformationByHandle(file.get(), &info)) return false;
    id = { info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow };
    return true;
}
}
RecycleResult Recycle(HWND owner, const vector<wstring>& paths) {
    if (!owner || Busy() || paths.empty()) return RecycleResult::Failed;
    Interaction lock;
    vector<RecycleEntry> ids(paths.size());
    bool common = false, shortcut = false, folder = false;
    wstring detail;
    const wstring personalDir = Directory();
    std::set<wstring, PathLess> unique;
    for (size_t i = 0; i < paths.size(); ++i) {
        auto& path = paths[i];
        if (!unique.insert(path).second || !ReadEntry(path, ids[i])) return RecycleResult::Failed;
        auto dir = path.substr(0, path.rfind(L'\\'));
        if (_wcsicmp(dir.c_str(), personalDir.c_str())) common = true;
        if (i < 5) detail += L"\n" + path;
        DWORD attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) return RecycleResult::Failed;
        if (attr & FILE_ATTRIBUTE_DIRECTORY) folder = true;
        else {
            auto name = logic::Lower(path);
            if (name.ends_with(L".lnk") || name.ends_with(L".url")) shortcut = true;
        }
    }
    if (paths.size() > 5) detail += L"\n…";
    if (folder) detail += L"\n\n所选文件夹中的内容也会一起移动。";
    if (shortcut) detail += L"\n\n快捷方式指向的程序和文件会保留。";
    if (common) detail += L"\n\n包含公共桌面项目，会影响本机其他用户。";
    wstring text = (paths.size() == 1 ? L"确定将此项目移到回收站吗？" :
        L"确定将这 " + std::to_wstring(paths.size()) + L" 个项目移到回收站吗？") + L"\n" + detail;
    if (MessageBoxW(owner, text.c_str(), L"移到回收站", MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDOK)
        return RecycleResult::Cancelled;
    winrt::com_ptr<IFileOperation> op;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(op.put()))) ||
        FAILED(op->SetOwnerWindow(owner)) ||
        FAILED(op->SetOperationFlags(FOFX_RECYCLEONDELETE | FOFX_ADDUNDORECORD | FOF_WANTNUKEWARNING)))
        return RecycleResult::Failed;
    for (size_t i = 0; i < paths.size(); ++i) {
        RecycleEntry now{};
        winrt::com_ptr<IShellItem> item;
        if (!ReadEntry(paths[i], now) || now != ids[i] ||
            FAILED(SHCreateItemFromParsingName(paths[i].c_str(), nullptr, IID_PPV_ARGS(item.put()))))
            return RecycleResult::Failed;
        PWSTR resolved = nullptr;
        bool same = SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &resolved)) && resolved &&
            !_wcsicmp(paths[i].c_str(), resolved);
        CoTaskMemFree(resolved);
        if (!same || FAILED(op->DeleteItem(item.get(), nullptr))) return RecycleResult::Failed;
    }
    // 不用 DeleteFile、RemoveDirectory 或永久删除命令作为失败回退。
    HRESULT hr = op->PerformOperations();
    BOOL aborted = FALSE;
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED) || hr == E_ABORT) return RecycleResult::Cancelled;
    if (FAILED(hr) || FAILED(op->GetAnyOperationsAborted(&aborted))) return RecycleResult::Failed;
    if (aborted) return RecycleResult::Cancelled;
    for (auto& path : paths) {
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return RecycleResult::Failed;
        auto err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) return RecycleResult::Failed;
    }
    return RecycleResult::Done;
}

bool Paste(HWND /*owner*/) {
    if (Busy()) return false;
    Interaction lock;
    winrt::com_ptr<IDataObject> data;
    winrt::com_ptr<IShellItem> folder;
    winrt::com_ptr<IDropTarget> target;
    auto dir = Directory();
    if (dir.empty() || FAILED(OleGetClipboard(data.put())) || !data ||
        FAILED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(folder.put()))) ||
        FAILED(folder->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(target.put())))) return false;
    // 复制和剪切由剪贴板提供者决定。没有来源首选效果时只允许复制。
    DWORD allowed = DROPEFFECT_COPY;
    FORMATETC format{ (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med{};
    if (SUCCEEDED(data->GetData(&format, &med))) {
        if (med.tymed == TYMED_HGLOBAL && GlobalSize(med.hGlobal) >= sizeof(DWORD)) {
            if (auto p = (DWORD*)GlobalLock(med.hGlobal)) {
                if ((*p & DROPEFFECT_MOVE) && !(*p & DROPEFFECT_COPY)) allowed = DROPEFFECT_MOVE;
                GlobalUnlock(med.hGlobal);
            }
        }
        ReleaseStgMedium(&med);
    }
    DWORD effect = allowed, keys = allowed == DROPEFFECT_COPY ? MK_CONTROL : MK_SHIFT;
    POINT pt{}; GetCursorPos(&pt);
    POINTL pos{ pt.x, pt.y };
    if (FAILED(target->DragEnter(data.get(), MK_LBUTTON | keys, pos, &effect))) return false;
    if (!(effect & allowed)) { target->DragLeave(); return false; }
    effect = allowed;
    return SUCCEEDED(target->Drop(data.get(), keys, pos, &effect));
}
bool CopyHere(HWND owner, const vector<wstring>& paths) {
    if (Busy()) return false;
    Interaction lock;
    auto src = Selection(paths);
    auto dir = Directory();
    winrt::com_ptr<IShellItem> dest;
    winrt::com_ptr<IFileOperation> op;
    return src && !dir.empty() &&
        SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(dest.put()))) &&
        SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(op.put()))) &&
        SUCCEEDED(op->SetOwnerWindow(owner)) && SUCCEEDED(op->SetOperationFlags(FOF_RENAMEONCOLLISION | FOF_ALLOWUNDO)) &&
        SUCCEEDED(op->CopyItems(src.get(), dest.get())) && SUCCEEDED(op->PerformOperations());
}
bool DragOut(HWND owner, const vector<wstring>& paths) {
    if (Busy()) return false;
    Interaction lock;
    auto items = Selection(paths);
    winrt::com_ptr<IDataObject> data;
    DWORD effect = 0;
    return items && SUCCEEDED(items->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(data.put()))) &&
        SHDoDragDrop(owner, data.get(), nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect) == DRAGDROP_S_DROP;
}
bool DesktopPath(const wstring& path) {
    auto slash = path.rfind(L'\\');
    if (slash == wstring::npos || slash + 1 == path.size()) return false;
    auto dir = path.substr(0, slash);
    for (auto& id : { FOLDERID_Desktop, FOLDERID_PublicDesktop }) {
        PWSTR p = nullptr;
        bool match = SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p && !_wcsicmp(dir.c_str(), p);
        CoTaskMemFree(p);
        if (match) return true;
    }
    return false;
}
bool ValidName(const wstring& name) {
    if (name.empty() || name.size() > 255 || name.back() == L'.' || name.back() == L' ' ||
        name.find_first_of(L"\\/:*?\"<>|") != wstring::npos ||
        std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; })) return false;
    auto stem = logic::Lower(name.substr(0, name.find(L'.')));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (stem == L"con" || stem == L"nul" || stem == L"prn" || stem == L"aux" || stem == L"conin$" || stem == L"conout$") return false;
    return !(stem.size() == 4 && (stem.starts_with(L"com") || stem.starts_with(L"lpt")) &&
        wstring(L"123456789¹²³").find(stem.back()) != wstring::npos);
}

void Popup(HWND owner, POINT at, bool folderOnly) {
    if (!owner || Busy()) return;
    Interaction lock;
    auto dir = Directory();
    HMENU popup = CreatePopupMenu();
    if (!popup || dir.empty()) {
        if (popup) DestroyMenu(popup);
        OpenFolder(owner);
        return;
    }
    Activate(owner);
    ShellBackground background;
    NewMenu native;
    int pos = -1;
    if (!folderOnly) {
        pos = background.Attach(owner, popup);
        if (pos >= 0) DeleteMenu(popup, pos, MF_BYPOSITION);
    }
    bool attached = native.Attach(owner, popup, dir, false, pos);
    if (!attached) AppendMenuW(popup, MF_STRING, 1, L"打开桌面文件夹…");
    if (!folderOnly) {
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup, MF_STRING, 2, L"刷新(&E)\tF5");
    }
    UINT id = folderOnly ? native.FolderCommand() :
        TrackPopupMenuEx(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, owner, nullptr);
    HWND notify = (HWND)GetWindowLongPtrW(owner, GWLP_USERDATA);
    if (id == 1 || (folderOnly && !id)) OpenFolder(owner);
    else if (id == 2 || native.Invoke(id, at)) {
        if (notify) PostMessageW(notify, refresh, 0, 0);
    } else if (id) background.Invoke(id, at, dir);
    DestroyMenu(popup);
    PostMessageW(owner, WM_NULL, 0, 0);
}
}
