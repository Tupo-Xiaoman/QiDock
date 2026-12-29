// 从真实 Shell 扩展枚举“新建”，只使用临时目录和不可见的消息窗口，绝不执行系统菜单项。
#include "../src/desktop.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <ole2.h>

namespace fs = std::filesystem;
Config g_cfg;
int wmain() {
    using namespace desktop;
    assert(ValidName(L"项目 1.txt") && ValidName(L".gitignore") && ValidName(L"新的文件夹"));
    for (auto s : { L"", L"..", L"NUL.txt", L"com1", L"abc.", L"..\\other", L"f:x", L"q?", L"lpt2 .pdf" })
        assert(!ValidName(s));
    assert(SUCCEEDED(OleInitialize(nullptr)));
    auto dir = fs::temp_directory_path() / (L"QiDock-NewMenu-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    assert(fs::create_directory(dir));
    HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    assert(owner && !Busy() && TakeCreated().empty());
    HWND focus = CreateMenuOwner(owner);
    RECT rc{};
    assert(focus && GetWindowRect(focus, &rc) && IsRectEmpty(&rc));
    assert(!IsWindowVisible(focus));
    DestroyWindow(focus);
    for (int n = 0; n < 2; ++n) {
        HMENU parent = CreatePopupMenu();
        assert(parent && AppendMenuW(parent, MF_STRING, 1, L"打开"));
        {
            NewMenu menu;
            assert(!menu.Attach(nullptr, parent, dir.wstring(), false) && !Busy());
            assert(menu.Attach(owner, parent, dir.wstring(), false) && Busy());
            assert(!menu.Attach(owner, parent, dir.wstring(), false));
            assert(AppendMenuW(parent, MF_STRING, 1000, L"移到收纳盒"));
            assert(GetMenuItemID(parent, 0) == 1 && GetMenuItemID(parent, GetMenuItemCount(parent) - 1) == 1000);
            int index = 1;
            while (index < GetMenuItemCount(parent) && !GetSubMenu(parent, index)) ++index;
            HMENU sub = GetSubMenu(parent, index);
            assert(sub);
            SendMessageW(owner, WM_INITMENUPOPUP, (WPARAM)sub, MAKELPARAM(index, 0));
            int count = 0;
            for (int i = 0; i < GetMenuItemCount(sub); ++i) {
                MENUITEMINFOW item{ sizeof item };
                item.fMask = MIIM_ID | MIIM_FTYPE | MIIM_SUBMENU;
                assert(GetMenuItemInfoW(sub, i, TRUE, &item));
                if ((item.fType & MFT_SEPARATOR) || item.hSubMenu) continue;
                assert(item.wID >= NewMenu::first && item.wID <= NewMenu::last);
                ++count;
            }
            assert(count >= 2);
            UINT folder = menu.FolderCommand();
            assert(folder >= NewMenu::first && folder <= NewMenu::last);
            assert(!menu.Invoke(0, {}) && !menu.Invoke(1, {}) && !menu.Invoke(1000, {}));
            SendMessageW(owner, WM_UNINITMENUPOPUP, (WPARAM)sub, 0);
            DestroyMenu(parent);
            printf("native shell OK: pass %d, %d New commands, no conflicts\n", n + 1, count);
        }
        assert(!Busy() && TakeCreated().empty() && fs::is_empty(dir));
    }
    DestroyWindow(owner);
    assert(fs::remove(dir));
    OleUninitialize();
}
