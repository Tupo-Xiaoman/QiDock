// 完整桌面的散放图标。只移动本程序的显示坐标，不调整 Explorer 或卡片的布局。
#include "widgets.h"
#include "desktop.h"
#include "surface_layout.h"
#include <shlobj.h>
#include <cmath>

using surface::Center;
namespace {
bool Down(int key) { return GetKeyState(key) < 0; }
POINT Screen(HWND h, POINT p) { ClientToScreen(h, &p); return p; }
void LaunchFile(const wstring& path) { AppInfo app; app.exe = path; Launch(app); }
wstring Suffix(const wstring& p) {
    auto dot = p.rfind(L'.');
    return dot == wstring::npos || dot < p.rfind(L'\\') ? L"" : logic::Lower(p.substr(dot));
}
}

void Desk::SortSurface() {
    const int by = g_cfg.view.sort;
    std::stable_sort(g_cfg.loose.begin(), g_cfg.loose.end(), [&](const auto& a, const auto& b) {
        auto& x = files_[a.path]; auto& y = files_[b.path];
        if (x.folder != y.folder) return x.folder;
        if (by == 1 && x.bytes != y.bytes) return x.bytes > y.bytes;
        if (by == 2 && !x.folder && Suffix(a.path) != Suffix(b.path)) return Suffix(a.path) < Suffix(b.path);
        if (by == 3 && x.modified != y.modified) return x.modified > y.modified;
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, SORT_DIGITSASNUMBERS | NORM_IGNORECASE,
            x.name.c_str(), -1, y.name.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
}
void Desk::DrawSurface(bool commit) {
    if (!floor_ || selecting_) return;
    floor_.Children().RemoveAll();
    tiles_.clear(); marquee_ = nullptr;
    auto& view = g_cfg.view;
    if (!menuOwner_ || g_cfg.oldIcons || !view.show || g_cfg.loose.empty()) {
        selected_.clear(); page_ = 0; pages_ = 1;
        return;
    }
    vector<RECT> blocks;
    for (auto& c : cards_) if (!c.popup && c.gx >= 0)
        blocks.push_back({ (LONG)c.x - 2, (LONG)c.y - 2, (LONG)(c.x + c.w) + 2, (LONG)(c.y + c.h) + 2 });
    int px = std::max(20, (int)P(view.size == 0 ? 36.f : view.size == 1 ? 52.f : 72.f));
    iconPx_ = px;
    int w = std::max(px + 12, (int)P(view.size == 2 ? 114.f : 96.f)), h = px + std::max(22, (int)P(36));
    int gap = std::max(2, (int)P(5));
    RECT bounds{ gap, (LONG)P(46), W_ - gap, std::min<LONG>(H_, (LONG)dockTop_) - gap };
    surface::Grid grid(bounds, w, h, gap, blocks);
    if (view.arrange) SortSurface();
    struct Located { Config::Loose* file; RECT rc; int page; };
    vector<Located> layout;
    int page = 0;
    bool positioned = false;
    for (auto& file : g_cfg.loose) {
        auto& data = files_[file.path];
        if (data.gone || data.name.empty()) continue;
        POINT at{ -1, -1 };
        if (!view.arrange && file.x >= 0 && file.y >= 0)
            at = { MulDiv(file.x, W_, 10000), MulDiv(file.y, H_, 10000) };
        RECT r{};
        if (!grid.Place(at, view.snap, r)) {
            grid.ClearPage();
            if (!grid.Place(at, view.snap, r)) break;
            ++page;
        }
        if (!view.arrange && (file.x < 0 || file.y < 0 || (commit && selected_.contains(file.path)))) {
            file = surface::Position(file.path, Center(r), W_, H_);
            positioned = true;
        }
        if (!rename_.empty() && !_wcsicmp(rename_.c_str(), file.path.c_str())) page_ = page;
        layout.push_back({ &file, r, page });
    }
    if (positioned && !commit) g_cfg.SaveSurface();
    pages_ = page + 1;
    page_ = std::clamp(page_, 0, page);
    Selection visible;
    auto& comp = g_gfx.comp;
    auto mark = MakeRound(w, h, P(7), 0x733C91FD);
    auto markBrush = g_gfx.Brush(mark);
    for (auto& pos : layout) if (pos.page == page_) {
        auto& path = pos.file->path;
        visible.insert(path);
        auto& f = files_[path];
        Tile t{ path, pos.rc };
        t.root = comp.CreateContainerVisual();
        t.root.Size({ (float)w, (float)h });
        t.root.Offset({ (float)t.rc.left, (float)t.rc.top, 0 });
        floor_.Children().InsertAtTop(t.root);
        t.mark = comp.CreateSpriteVisual();
        t.mark.Size(t.root.Size()); t.mark.Brush(markBrush); t.root.Children().InsertAtTop(t.mark);
        t.icon = comp.CreateSpriteVisual();
        t.icon.Size({ (float)px, (float)px });
        t.icon.Offset({ (float)((w - px) / 2), P(5), 0 });
        if (f.icon) t.icon.Brush(f.icon);
        else t.icon.Brush(g_gfx.Brush(MakeRound(px, px, P(9), f.folder ? 0xFFFFCA52 : 0xDBFFFFFF)));
        t.root.Children().InsertAtTop(t.icon);
        int pad = std::max(3, (int)P(5));
        auto text = MakeText(f.name, std::max(11.f, P(15)), FW_MEDIUM, 0xFFFFFFFF, w - 4);
        auto halo = MakeHalo(text, pad, .94f);
        Put(t.root, halo, (float)((w - halo.w) / 2), px + P(9) - pad);
        tiles_.push_back(std::move(t));
    }
    std::erase_if(selected_, [&](const auto& p) { return !visible.contains(p); });
    MarkSelection();
    if (pages_ > 1 || layout.empty()) {
        wstring note = layout.empty() ? L"桌面空间不足 · 右键打开桌面文件夹" :
            L"滚轮翻页   " + std::to_wstring(page_ + 1) + L" / " + std::to_wstring(pages_);
        auto label = MakeText(note, P(14), FW_MEDIUM, 0xFFFFFFFF, W_ / 3);
        Put(floor_, MakeRound(label.w + 24, label.h + 10, P(10), 0xAC14181D), P(8), P(6));
        Put(floor_, label, P(8) + 12, P(6) + 5);
    }
}
void Desk::MarkSelection() {
    for (auto& t : tiles_) t.mark.Opacity(selected_.contains(t.path) ? 1.f : hoverFile_ == t.path ? .4f : 0.f);
}
vector<wstring> Desk::Selected() const {
    vector<wstring> paths;
    for (auto& t : tiles_) if (selected_.contains(t.path)) paths.push_back(t.path);
    // 按用户原来的顺序送给 Shell，不按路径排序。展开层和缩略图指向同一文件。
    if (!boxSelection_.empty()) {
        Selection pending = boxSelection_;
        for (auto& b : g_cfg.boxes) for (auto& path : b.items) if (pending.erase(path)) {
            auto f = files_.find(path);
            if (f != files_.end() && !f->second.gone) paths.push_back(path);
        }
    }
    return paths;
}
void Desk::ReturnFile(const wstring& path, int box) { ReturnFiles({ path }, box); }
void Desk::ReturnFiles(const vector<wstring>& paths, int box) {
    auto* b = g_cfg.FindBox(box);
    if (!b || paths.empty()) return;
    Selection moving(paths.begin(), paths.end());
    for (auto& path : paths) if (!desktop::DesktopPath(path)) return;
    for (auto& other : g_cfg.boxes) if (other.id != box)
        for (auto& p : other.items) if (moving.contains(p)) return;
    auto before = b->items;
    if (std::erase_if(b->items, [&](auto& p) { return moving.contains(p); }) != moving.size()) {
        b->items = std::move(before); return;
    }
    bool show = g_cfg.view.show;
    g_cfg.view.show = true;
    size_t n = g_cfg.loose.size();
    for (auto& path : paths) g_cfg.loose.push_back({ path });
    if (!g_cfg.SaveBoxes(false, true)) {
        b->items = std::move(before); g_cfg.loose.resize(n); g_cfg.view.show = show; return;
    }
    ClearBoxSelection(); selected_ = std::move(moving); anchor_ = paths.front();
    FillBoxes(box); ClosePopup(); DrawSurface(); Changed();
}
void Desk::RenameFile(wstring path, vector<wstring> group) {
    if (selecting_ || desktop::Busy()) return;
    HWND owner = FileOwner();
    if (!owner) return;
    if (!desktop::DesktopPath(path)) {
        AppInfo app; app.exe = L"explorer.exe"; app.args = L"/select,\"" + path + L"\""; Launch(app); return;
    }
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) { RefreshItems(); return; }
    RECT rc{};
    int source = -1;
    for (auto& t : tiles_) if (!_wcsicmp(t.path.c_str(), path.c_str())) {
        rc = t.rc; rc.top += iconPx_ + (LONG)P(7);
        if (group.size() < 2) ClearBoxSelection();
        path = t.path; anchor_ = path;
        if (group.size() < 2) selected_ = { path };
        MarkSelection();
        break;
    }
    if (IsRectEmpty(&rc)) {
        // 展开层优先。新建项可能在最后一行，先让该行滚到可见区域。
        Card* card = nullptr;
        for (auto& b : g_cfg.boxes) for (auto& item : b.items) if (!_wcsicmp(item.c_str(), path.c_str())) {
            source = b.id; path = item; break;
        }
        for (auto& c : cards_) if (c.kind == Boxes && c.box == source && (c.popup || c.gx >= 0)) card = &c;
        if (card && !card->grid && !card->popup &&
            std::none_of(card->cells.begin(), card->cells.end(), [&](auto& q) { return q.path == path; })) {
            Open(*card);
            if (!cards_.empty() && cards_.back().popup) card = &cards_.back();
        }
        if (card) {
            fileBox_ = source; boxAnchor_ = path; lastBoxPath_.clear();
            if (group.size() < 2) {
                selected_.clear(); anchor_.clear(); MarkSelection();
                boxSelection_ = { path };
            } else SyncFileFocus();
            MarkBoxSelection();
            for (int i = 0; i < (int)card->cells.size(); ++i) {
                auto& q = card->cells[i];
                if (q.path != path) continue;
                ShowCell(*card, i);
                auto off = q.v.Offset(); auto icon = q.icon.Offset();
                auto size = q.icon.Size();
                int left = (int)std::round(card->x + off.x + icon.x);
                int top = (int)std::round(card->y + off.y + icon.y + size.y + (card->grid ? P(44) - P(card->scroll) : 0));
                rc = { left, top, left + (LONG)size.x, top + (LONG)P(30) };
                break;
            }
        }
    }
    if (IsRectEmpty(&rc)) { desktop::OpenFolder(owner); return; }
    auto original = path.substr(path.rfind(L'\\') + 1);
    bool folder = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    auto ext = folder ? wstring() : Suffix(path);
    bool shortcut = ext == L".lnk" || ext == L".url";
    auto name = shortcut ? original.substr(0, original.size() - ext.size()) : original;
    size_t end = name.rfind(L'.');
    if (folder || shortcut || end == 0 || end == wstring::npos) end = name.size();
    int w = std::min(W_, (int)P(210)), h = std::min(H_, (int)P(32));
    int x = std::clamp((int)Center(rc).x - w / 2, 0, W_ - w), y = std::clamp((int)rc.top, 0, H_ - h);
    RECT edit{ x, y, x + w, y + h }; OffsetRect(&edit, mon_.rc.left, mon_.rc.top);
    if (group.size() > 1) {
        auto base = name.substr(0, end);
        AskText(owner, edit, std::max(12.f, P(15)), base, L"批量重命名", [this, owner, group, base](const wstring& text) {
            if (!alive_ || text == base || !IsWindow(owner)) return;
            auto hr = desktop::RenameGroup(owner, group, text);
            // 同批次改名由扫描按文件 ID 对应回原有位置，也覆盖部分成功的情况。
            RefreshItems();
            if (FAILED(hr) && hr != E_ABORT && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED))
                MessageBoxW(owner, L"未能完成批量重命名，请检查名称冲突和文件权限。", L"重命名", MB_ICONWARNING);
        }, (int)end);
        return;
    }
    AskText(owner, edit, std::max(12.f, P(15)), name, L"名称", [this, path, original, owner, source, ext, shortcut](const wstring& value) {
        if (!alive_ || !IsWindow(owner)) return;
        auto leaf = value;
        if (shortcut && !logic::Lower(leaf).ends_with(ext)) leaf += original.substr(original.size() - ext.size());
        if (leaf == original) return;
        auto target = path.substr(0, path.rfind(L'\\') + 1) + leaf;
        auto hr = desktop::Rename(owner, path, leaf);
        if (hr == E_ABORT || hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
        if (FAILED(hr)) {
            auto msg = hr == E_INVALIDARG ? L"名称中含有 Windows 不支持的字符或保留名。" :
                hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS) || hr == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) ?
                L"已经有同名文件或文件夹，请换个名称。" : L"无法重命名。请检查文件是否被占用，或是否有权限。";
            MessageBoxW(owner, msg, L"重命名", MB_ICONWARNING);
            if (alive_ && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
                rename_ = path; PostMessageW(input_, desktop::edit, 0, 0);
            }
            return;
        }
        // 只替换原来的那一项，保留盒子内的次序和桌面位置。新名称若有离线占位，防止重复。
        bool boxed = source >= 0, inBox = false;
        std::set<int> refill;
        for (auto& b : g_cfg.boxes) {
            if (boxed && _wcsicmp(path.c_str(), target.c_str()) &&
                std::erase_if(b.items, [&](const auto& p) { return !_wcsicmp(p.c_str(), target.c_str()); })) refill.insert(b.id);
            for (auto& item : b.items) {
                if (!_wcsicmp(item.c_str(), path.c_str())) { item = target; refill.insert(b.id); }
                if (!_wcsicmp(item.c_str(), target.c_str())) inBox = true;
            }
        }
        if (inBox) {
            bool removed = std::erase_if(g_cfg.loose, [&](const auto& item) {
                return !_wcsicmp(item.path.c_str(), path.c_str()) || !_wcsicmp(item.path.c_str(), target.c_str());
            }) != 0;
            if (boxed) g_cfg.SaveBoxes(false, removed);
            else if (removed) g_cfg.SaveSurface();
        } else {
            for (auto& item : g_cfg.loose) if (!_wcsicmp(item.path.c_str(), path.c_str())) item.path = target;
            g_cfg.SaveSurface();
        }
        files_.erase(path); files_.erase(target);
        if (boxed) { boxSelection_ = { target }; boxAnchor_ = target; fileBox_ = source; }
        else { selected_ = { target }; anchor_ = target; }
        RefreshItems();
        for (int id : refill) FillBoxes(id);
        MarkBoxSelection();
    }, (int)end);
}

namespace {
// 采用系统菜单的键盘导航、字号、边距和高对比度设置。首屏只放常用操作。
struct MenuArt {
    vector<HBITMAP> icons;
    ~MenuArt() { for (auto h : icons) DeleteObject(h); }
    void Glyph(HMENU menu, int pos, const wchar_t* glyph, HWND owner) {
        int n = std::max(16, MulDiv(16, GetDpiForWindow(owner), 96));
        auto image = MakeText(glyph, (float)n, FW_NORMAL, 0xFF468DED, n + 2, L"Segoe Fluent Icons");
        BITMAPINFO info{};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), image.w, -image.h, 1, 32, BI_RGB };
        void* bits = nullptr;
        auto bmp = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp) return;
        icons.push_back(bmp);
        memcpy(bits, image.px.data(), image.px.size() * sizeof(uint32_t));
        MENUITEMINFOW mi{ sizeof mi }; mi.fMask = MIIM_BITMAP; mi.hbmpItem = bmp;
        SetMenuItemInfoW(menu, pos, TRUE, &mi);
    }
};
}
void Desk::BackgroundMenu(POINT p, bool folder) {
    if (!menuOwner_ || desktop::Busy() || g_cfg.oldIcons) return;
    targetBox_ = -1; requested_ = p; pasteUntil_ = 0;
    auto at = Screen(input_, p);
    if (folder) { desktop::Popup(menuOwner_, at, true); return; }
    enum : UINT { REFRESH = 1, PASTE, DISPLAY, THEME, MORE, OPEN, SNAP, AUTO, SHOW, SMALL = 20, SORT = 30 };
    auto& v = g_cfg.view;
    UINT id = 0;
    {
        HMENU m = CreatePopupMenu();
        if (!m) return;
        desktop::Activate(menuOwner_);
        MenuArt art;
        auto row = [&](UINT_PTR cmd, const wchar_t* title, const wchar_t* glyph, UINT flags = MF_STRING) {
            if (AppendMenuW(m, flags, cmd, title)) art.Glyph(m, GetMenuItemCount(m) - 1, glyph, menuOwner_);
        };
        auto line = [&] { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
        auto toggle = [](HMENU sub, UINT cmd, const wchar_t* title, bool value) {
            AppendMenuW(sub, MF_STRING | (value ? MF_CHECKED : 0), cmd, title);
        };
        HMENU view = CreatePopupMenu(), order = CreatePopupMenu();
        const wchar_t* labels[] = { L"小图标(&N)", L"中等图标(&M)", L"大图标(&R)" };
        for (int i = 2; i >= 0; --i) AppendMenuW(view, MF_STRING, SMALL + i, labels[i]);
        CheckMenuRadioItem(view, 0, 2, 2 - v.size, MF_BYPOSITION);
        AppendMenuW(view, MF_SEPARATOR, 0, nullptr);
        toggle(view, AUTO, L"自动排列图标(&A)", v.arrange);
        toggle(view, SNAP, L"将图标与网格对齐(&I)", v.snap);
        AppendMenuW(view, MF_SEPARATOR, 0, nullptr);
        toggle(view, SHOW, L"显示桌面图标(&D)", v.show);
        const wchar_t* sort[] = { L"名称(&N)", L"大小(&S)", L"项目类型(&T)", L"修改日期(&D)" };
        for (int i = 0; i < 4; ++i) AppendMenuW(order, MF_STRING, SORT + i, sort[i]);
        if (v.arrange) CheckMenuRadioItem(order, SORT, SORT + 3, SORT + v.sort, MF_BYCOMMAND);
        row((UINT_PTR)view, L"查看(&V)", L"\xE80A", MF_POPUP);
        row((UINT_PTR)order, L"排序方式(&O)", L"\xE8CB", MF_POPUP);
        row(REFRESH, L"刷新(&E)\tF5", L"\xE72C");
        line();
        bool canPaste = IsClipboardFormatAvailable(CF_HDROP) ||
            IsClipboardFormatAvailable(RegisterClipboardFormatW(CFSTR_SHELLIDLIST)) ||
            IsClipboardFormatAvailable(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW));
        row(PASTE, L"粘贴(&P)\tCtrl+V", L"\xE77F", canPaste ? MF_STRING : MF_GRAYED);
        desktop::NewMenu native;
        int pos = GetMenuItemCount(m);
        if (native.Attach(menuOwner_, m, desktop::Directory(), false)) art.Glyph(m, pos, L"\xE710", menuOwner_);
        line();
        row(OPEN, L"打开桌面文件夹", L"\xE8B7");
        row(DISPLAY, L"显示设置(&D)", L"\xE7F4");
        row(THEME, L"个性化(&R)", L"\xE790");
        line();
        row(MORE, L"显示更多选项\tShift+F10", L"\xE712");
        id = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, menuOwner_, nullptr);
        if (native.Invoke(id, at)) PostMessageW(input_, desktop::refresh, 0, 0);
        DestroyMenu(m);
        PostMessageW(menuOwner_, WM_NULL, 0, 0);
    }
    if (id == MORE) desktop::Popup(menuOwner_, at);
    else if (id == REFRESH) RefreshItems();
    else if (id == PASTE) PasteAt(p);
    else if (id == OPEN) desktop::OpenFolder(menuOwner_);
    else if (id == DISPLAY || id == THEME)
        ShellExecuteW(menuOwner_, L"open", id == DISPLAY ? L"ms-settings:display" : L"ms-settings:personalization", nullptr, nullptr, SW_SHOWNORMAL);
    else {
        const auto before = v; auto prev = g_cfg.loose;
        if (id >= SMALL && id <= SMALL + 2) v.size = id - SMALL;
        else if (id == SNAP) v.snap = !v.snap;
        else if (id == SHOW) v.show = !v.show;
        else if (id == AUTO) v.arrange = !v.arrange;
        else if (id >= SORT && id <= SORT + 3) {
            v.sort = id - SORT; SortSurface();
            for (auto& item : g_cfg.loose) item.x = item.y = -1;
            page_ = 0;
        } else return;
        if (!g_cfg.SaveSurface()) { v = before; g_cfg.loose = std::move(prev); }
        DrawSurface();
    }
}
void Desk::PasteAt(POINT p, int box) {
    requested_ = p; targetBox_ = box; pasteUntil_ = GetTickCount64() + 5000;
    ClearBoxSelection(); selected_.clear(); anchor_.clear(); MarkSelection();
    if (!desktop::Paste(FileOwner())) {
        pasteUntil_ = 0; targetBox_ = -1;
        if (onNotify) onNotify(L"\xE7BA", L"剪贴板里没有可粘贴的文件", 0xFFE9B058);
    }
    RefreshItems();
}
void Desk::RecycleItems(const vector<wstring>& paths) {
    auto result = desktop::Recycle(FileOwner(), paths);
    // 按磁盘实际结果更新。取消、权限不足及部分完成时也不能先删掉收纳记录。
    RefreshItems();
    if (result == desktop::RecycleResult::Done) {
        if (onNotify) onNotify(L"\xE74D", L"已移到回收站", 0xFF7ED6AE);
    } else if (result == desktop::RecycleResult::Failed) {
        const wchar_t* error = L"未能移到回收站，请在文件所在位置检查是否被占用或已更改。";
        if (onNotify && g_cfg.style.island) onNotify(L"\xE7BA", error, 0xFFE9B058);
        else MessageBoxW(menuOwner_ ? menuOwner_ : input_, error, L"移到回收站", MB_ICONWARNING);
    }
}
void Desk::FileMenu(POINT p, const char* verb) {
    FileAction(Selected(), p, -1, verb);
}
void Desk::SurfaceKey(WPARAM key) {
    if (key == VK_ESCAPE) {
        if (selecting_) EndSelection(false, {});
        else { ClosePopup(); if (edit_) SetEdit(false); ClearBoxSelection(); selected_.clear(); anchor_.clear(); MarkSelection(); }
        return;
    }
    if (selecting_ || press_ >= 0 || lift_.on || edit_ || desktop::Busy() ||
        std::any_of(cards_.begin(), cards_.end(), [](const auto& c) { return c.popup; })) return;
    POINT p{}; GetCursorPos(&p); ScreenToClient(input_, &p);
    if (p.x < 0 || p.y < 0 || p.x >= W_ || p.y >= H_) p = { W_ / 2, H_ / 2 };
    bool ctrl = Down(VK_CONTROL), shift = Down(VK_SHIFT);
    auto paths = Selected();
    if (key == VK_F5) { RefreshItems(); return; }
    if (ctrl && shift && key == 'N') { ClearBoxSelection(); selected_.clear(); MarkSelection(); BackgroundMenu(p, true); return; }
    if (ctrl && key == 'V') { PasteAt(p); return; }
    if (ctrl && key == 'A') {
        for (auto& t : tiles_) selected_.insert(t.path);
        for (auto& c : cards_) if (c.kind == Boxes && c.gx >= 0) for (auto& q : c.cells) {
            auto rc = VisibleCell(c, q);
            if (!IsRectEmpty(&rc)) boxSelection_.insert(q.path);
        }
        SyncFileFocus(); MarkBoxSelection(); MarkSelection(); return;
    }
    if (key == VK_APPS || (shift && key == VK_F10)) {
        if (!paths.empty()) { for (auto& t : tiles_) if (t.path == paths.front()) p = Center(t.rc); FileMenu(p); }
        else if (shift) { requested_ = p; targetBox_ = -1; desktop::Popup(menuOwner_, Screen(input_, p)); }
        else BackgroundMenu(p);
        return;
    }
    if (key >= VK_LEFT && key <= VK_DOWN && !tiles_.empty()) {
        auto it = std::find_if(tiles_.begin(), tiles_.end(), [&](auto& t) { return t.path == anchor_; });
        auto best = tiles_.begin();
        if (it != tiles_.end()) {
            best = it;
            long long distance = LLONG_MAX;
            POINT from = Center(it->rc);
            for (auto i = tiles_.begin(); i != tiles_.end(); ++i) {
                POINT q = Center(i->rc);
                long long x = q.x - from.x, y = q.y - from.y;
                if ((key == VK_LEFT && x >= 0) || (key == VK_RIGHT && x <= 0) ||
                    (key == VK_UP && y >= 0) || (key == VK_DOWN && y <= 0)) continue;
                auto cost = x*x + y*y + 3 * ((key == VK_LEFT || key == VK_RIGHT) ? y*y : x*x);
                if (cost < distance) { distance = cost; best = i; }
            }
        }
        anchor_ = best->path; if (!shift) { selected_.clear(); ClearBoxSelection(); }
        selected_.insert(anchor_); MarkSelection();
        return;
    }
    if (paths.empty()) return;
    if (key == VK_F2) RenameFile(paths.front(), paths);
    else if (key == VK_RETURN && Down(VK_MENU)) FileMenu(p, "properties");
    else if (key == VK_RETURN) { for (auto& path : paths) LaunchFile(path); }
    else if (ctrl && (key == 'C' || key == 'X')) FileMenu(p, key == 'C' ? "copy" : "cut");
    else if (key == VK_DELETE) FileMenu(p, "delete");
}

void Desk::UpdateMarquee(POINT p) {
    RECT box{ std::min(p.x, start_.x), std::min(p.y, start_.y), std::max(p.x, start_.x) + 1, std::max(p.y, start_.y) + 1 };
    if (marqueeScope_ >= 0) {
        auto* card = At(marqueeScope_);
        if (!card) return;
        RECT clip = BoxViewport(*card);
        IntersectRect(&box, &box, &clip);
    }
    if (!marquee_) {
        // 放在卡片和展开层之上。九宫格只拉伸半透明中心，蓝色轮廓保持一个像素。
        Bitmap32 edge{ 3, 3, vector<uint32_t>(9, 0xFF3488EBu) };
        edge.px[4] = 0x3008182Eu;
        auto brush = g_gfx.comp.CreateNineGridBrush();
        brush.Source(g_gfx.Brush(edge)); brush.SetInsets(1.f);
        marquee_ = g_gfx.comp.CreateSpriteVisual();
        marquee_.Brush(brush);
        top_.Children().InsertAtTop(marquee_);
    }
    marquee_.Offset({ (float)box.left, (float)box.top, 0 });
    marquee_.Size({ (float)(box.right - box.left), (float)(box.bottom - box.top) });
    // 每帧从按下时的快照重算。缩回选框会取消刚才扫过的项目。
    Selection loose, boxed;
    if (marqueeKeys_) { loose = beforeSelect_; boxed = beforeBoxes_; }
    auto hit = [&](Selection& into, const wstring& path) {
        if (!(marqueeKeys_ & MK_CONTROL) || !into.erase(path)) into.insert(path);
    };
    if (marqueeScope_ < 0)
        for (auto& t : tiles_) if (surface::Intersects(box, t.rc)) hit(loose, t.path);
    for (auto& c : cards_) {
        if (c.kind != Boxes || (!c.popup && c.gx < 0)) continue;
        if (marqueeScope_ >= 0 ? c.uid != marqueeScope_ : c.popup) continue;
        if (!surface::Intersects(box, BoxViewport(c))) continue;
        for (auto& q : c.cells) {
            RECT r = VisibleCell(c, q);
            if (!IsRectEmpty(&r) && surface::Intersects(box, r)) hit(boxed, q.path);
        }
    }
    if (selected_ != loose) { selected_ = std::move(loose); MarkSelection(); }
    if (boxSelection_ != boxed) { boxSelection_ = std::move(boxed); MarkBoxSelection(); }
}
bool Desk::SurfaceInput(UINT m, WPARAM w, POINT p) {
    if (m == WM_MOUSELEAVE) {
        if (!hoverFile_.empty()) { hoverFile_.clear(); MarkSelection(); }
        return false;
    }
    if (m == WM_CAPTURECHANGED || m == WM_CANCELMODE || m == WM_LBUTTONUP) {
        if (!selecting_) return false;
        EndSelection(m == WM_LBUTTONUP, p); return true;
    }
    if (m != WM_LBUTTONDOWN && m != WM_RBUTTONUP && m != WM_MOUSEMOVE) return false;
    if (selecting_) {
        if (m != WM_MOUSEMOVE) return true;
        int dx = p.x - start_.x, dy = p.y - start_.y;
        if (!moving_ && abs(dx) < GetSystemMetrics(SM_CXDRAG) && abs(dy) < GetSystemMetrics(SM_CYDRAG)) return true;
        moving_ = true;
        if (pressed_.empty()) {
            UpdateMarquee(p);
        } else {
            // 拖出桌面层时让资源管理器、编辑器等应用处理真正的 Shell 拖放。
            POINT at = Screen(input_, p);
            HWND hit = WindowFromPoint(at);
            if (hit && hit != input_ && hit != visual_ && (w & MK_LBUTTON)) {
                auto files = Selected();
                EndSelection(false, p);
                desktop::DragOut(menuOwner_, files);
                RefreshItems();
                return true;
            }
            auto* target = Hit(p);
            bool boxed = target && target->kind == Boxes;
            for (auto& t : tiles_) if (selected_.contains(t.path)) {
                t.root.Offset({ (float)(t.rc.left + dx), (float)(t.rc.top + dy), 0 });
                t.root.Opacity(boxed ? .68f : .88f);
            }
            if (boxed) Ghost(true, target->x, target->y, target->w, target->h);
            else Ghost(false);
        }
        return true;
    }
    auto* card = Hit(p);
    bool active = menuOwner_ && !g_cfg.oldIcons && !edit_ && !card &&
        !std::any_of(cards_.begin(), cards_.end(), [](auto& c) { return c.popup; });
    wstring path;
    if (active) for (auto& t : tiles_) if (PtInRect(&t.rc, p)) { path = t.path; break; }
    if (m == WM_MOUSEMOVE) {
        if (hoverFile_ != path) { hoverFile_ = path; MarkSelection(); }
        return false;
    }
    int grip = -1;
    bool inside = false;
    if (!edit_ && m == WM_LBUTTONDOWN && card && card->kind == Boxes && card->grid) {
        auto view = BoxViewport(*card);
        int cell = CellAt(*card, p);
        RECT icon = cell < 0 ? RECT{} : VisibleCell(*card, card->cells[cell]);
        inside = PtInRect(&view, p) && !PtInRect(&icon, p);
    }
    if ((!active && !inside) || (m == WM_LBUTTONDOWN && path.empty() && EdgeAt(p, &grip))) {
        doublePath_.clear();
        return false;
    }
    desktop::Activate(FileOwner());
    lastBoxPath_.clear();
    bool ctrl = (w & MK_CONTROL) != 0, shift = (w & MK_SHIFT) != 0;
    if (m == WM_RBUTTONUP) {
        doublePath_.clear();
        if (path.empty()) { ClearBoxSelection(); selected_.clear(); anchor_.clear(); MarkSelection(); BackgroundMenu(p); }
        else {
            if (!selected_.contains(path)) { ClearBoxSelection(); selected_ = { path }; }
            anchor_ = path; MarkSelection(); FileMenu(p);
        }
        return true;
    }
    ULONGLONG now = GetTickCount64();
    if (!path.empty() && !ctrl && !shift && doublePath_ == path && now - doubleTime_ <= GetDoubleClickTime() &&
        abs(p.x - start_.x) <= GetSystemMetrics(SM_CXDOUBLECLK) && abs(p.y - start_.y) <= GetSystemMetrics(SM_CYDOUBLECLK)) {
        doublePath_.clear(); LaunchFile(path); return true;
    }
    doublePath_.clear(); start_ = p;
    beforeSelect_ = selected_; beforeBoxes_ = boxSelection_; collapse_ = false;
    marqueeScope_ = inside ? card->uid : -1;
    marqueeKeys_ = w & (MK_SHIFT | MK_CONTROL);
    if (path.empty()) {
        if (!ctrl && !shift) { selected_.clear(); boxSelection_.clear(); MarkBoxSelection(); }
    } else if (shift && !anchor_.empty()) {
        if (!ctrl) { selected_.clear(); ClearBoxSelection(); }
        bool between = false;
        for (auto& t : tiles_) {
            bool edge = t.path == anchor_ || t.path == path;
            if (edge || between) selected_.insert(t.path);
            if (edge && path != anchor_) between = !between;
        }
    } else {
        if (ctrl && selected_.erase(path)) { SyncFileFocus(); MarkSelection(); return true; }
        if (!ctrl && !selected_.contains(path)) { selected_.clear(); ClearBoxSelection(); }
        selected_.insert(path); anchor_ = path; collapse_ = !ctrl;
    }
    pressed_ = path; moving_ = false; selecting_ = true;
    MarkSelection(); SetCapture(input_);
    if (GetCapture() != input_) EndSelection(false, p);
    return true;
}
void Desk::EndSelection(bool drop, POINT p) {
    if (!selecting_) return;
    if (drop && pressed_.empty() && (moving_ || abs(p.x - start_.x) >= GetSystemMetrics(SM_CXDRAG)
        || abs(p.y - start_.y) >= GetSystemMetrics(SM_CYDRAG))) UpdateMarquee(p);
    selecting_ = false;
    if (GetCapture() == input_) ReleaseCapture();
    if (marquee_) { top_.Children().Remove(marquee_); marquee_ = nullptr; }
    marqueeScope_ = -1;
    if (pressed_.empty()) {
        if (!drop) { selected_ = std::move(beforeSelect_); boxSelection_ = std::move(beforeBoxes_); }
        if (!selected_.contains(anchor_)) {
            anchor_.clear();
            for (auto& t : tiles_) if (selected_.contains(t.path)) { anchor_ = t.path; break; }
        }
        SyncFileFocus(); MarkBoxSelection(); MarkSelection(); return;
    }
    if (!moving_) {
        if (drop && collapse_) {
            ClearBoxSelection();
            selected_ = { pressed_ };
            doubleTime_ = GetTickCount64(); doublePath_ = pressed_;
        }
        SyncFileFocus(); MarkSelection(); return;
    }
    Ghost(false);
    if (drop) {
        auto* card = Hit(p);
        if (card && card->kind == Boxes && (boxSelection_.empty() || !g_cfg.style.lock)) {
            auto paths = Selected();
            ClearBoxSelection(); MoveItems(paths, card->box); return;
        }
        if (!card && !g_cfg.view.arrange && p.x >= 0 && p.x < W_ && p.y >= 0 && p.y < H_) {
            auto before = g_cfg.loose;
            for (auto& item : g_cfg.loose) if (selected_.contains(item.path)) {
                for (auto& t : tiles_) if (t.path == item.path) {
                    POINT pos = Center(t.rc);
                    pos.x += p.x - start_.x; pos.y += p.y - start_.y;
                    item = surface::Position(item.path, pos, W_, H_);
                    break;
                }
            }
            // 先占用没拖动的图标位置，落点冲突时只给手中的图标寻找空位。
            std::stable_partition(g_cfg.loose.begin(), g_cfg.loose.end(), [&](const auto& f) { return !selected_.contains(f.path); });
            DrawSurface(true);
            if (g_cfg.SaveSurface()) return;
            g_cfg.loose = std::move(before);
        }
    }
    DrawSurface();
}
