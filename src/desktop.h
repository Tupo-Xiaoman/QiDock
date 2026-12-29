#pragma once
#include "common.h"

namespace desktop {
// 由 Windows 注册的 NewMenu 提供菜单、文件模板和创建命令。
class NewMenu {
    struct State;
    std::unique_ptr<State> state_;
public:
    NewMenu();
    ~NewMenu();
    NewMenu(const NewMenu&) = delete;
    NewMenu& operator=(const NewMenu&) = delete;
    bool Attach(HWND owner, HMENU parent, const wstring& directory, bool desktopVisible, int position = -1);
    UINT FolderCommand() const;
    bool Invoke(UINT command, POINT screen);
    static constexpr UINT first = 200, last = 999; // 盒子移动命令从 1000 开始
};

wstring Directory();
void OpenFolder(HWND owner);
HWND CreateMenuOwner(HWND notify);
void Activate(HWND owner);
void Popup(HWND owner, POINT screen, bool folderOnly = false);
inline constexpr UINT refresh = WM_APP + 63;
inline constexpr UINT key = WM_APP + 64;
inline constexpr UINT edit = WM_APP + 65;
inline constexpr UINT pasteBox = WM_APP + 66;
bool Busy();
vector<wstring> TakeCreated();
wstring TakeEdit();
// 只在用户明确选择文件命令后调用。空 verb 显示系统菜单。
enum class Action { Done, Open, Locate, Rename, Collect, Return, Detach, Recycle, Failed };
Action FileCommand(HWND owner, const vector<wstring>& paths, POINT at, const char* verb = nullptr,
    int* box = nullptr, int source = -1);
HRESULT Rename(HWND owner, const wstring& path, const wstring& name);
HRESULT RenameGroup(HWND owner, const vector<wstring>& paths, const wstring& base);
enum class RecycleResult { Cancelled, Done, Failed };
RecycleResult Recycle(HWND owner, const vector<wstring>& paths);
bool Paste(HWND owner);
bool CopyHere(HWND owner, const vector<wstring>& paths);
bool DragOut(HWND owner, const vector<wstring>& paths);
bool DesktopPath(const wstring& path);
bool ValidName(const wstring& name);
}
