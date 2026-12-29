// 盒内图标与散放图标共用文件操作。选区可以跨盒子，不改变收纳和摆放。
#include "widgets.h"
#include "desktop.h"

HWND Desk::FileOwner() {
    if (menuOwner_) return menuOwner_;
    // Windows 桌面模式下只在实际操作盒子时创建零面积键盘窗口，保持卡片外的输入区域不变。
    if (!boxOwner_) boxOwner_ = desktop::CreateMenuOwner(input_);
    return boxOwner_;
}
void Desk::MarkBoxSelection() {
    for (auto& c : cards_) if (c.kind == Boxes) {
        wuc::CompositionSurfaceBrush brush{ nullptr };
        for (auto& q : c.cells) {
            bool on = boxSelection_.contains(q.path);
            if (on == q.marked) continue;
            if (on && !q.mark) {
                auto size = c.grid ? q.v.Size() : q.icon.Size();
                float pad = c.grid ? P(1) : -P(3);
                int w = std::max(1, (int)(size.x - 2*pad)), h = std::max(1, (int)(size.y - 2*pad));
                if (!brush) brush = g_gfx.Brush(MakeRound(w, h, P(8), (Accent() & 0xFFFFFFu) | 0x78000000u));
                q.mark = g_gfx.comp.CreateSpriteVisual();
                q.mark.Size({ (float)w, (float)h });
                q.mark.Offset({ pad, pad, 0 });
                q.mark.Brush(brush);
                q.v.Children().InsertAtBottom(q.mark);
            }
            q.mark.IsVisible(on); q.marked = on;
        }
    }
}
// 仅当选区属于同一个盒子时，方向键和粘贴才由该盒子处理。
void Desk::SyncFileFocus() {
    fileBox_ = -1;
    if (boxSelection_.empty()) { boxAnchor_.clear(); return; }
    if (!selected_.empty()) return;
    for (auto& b : g_cfg.boxes) {
        size_t n = 0;
        for (auto& path : b.items) if (boxSelection_.contains(path)) {
            if (!n && !boxSelection_.contains(boxAnchor_)) boxAnchor_ = path;
            ++n;
        }
        if (n) {
            if (n == boxSelection_.size()) fileBox_ = b.id;
            return;
        }
    }
}
void Desk::ClearBoxSelection() {
    if (fileBox_ < 0 && boxSelection_.empty()) return;
    fileBox_ = -1; boxSelection_.clear(); boxAnchor_.clear(); lastBoxPath_.clear();
    MarkBoxSelection();
}
void Desk::ShowCell(Card& card, int index) {
    if (!card.grid || index < 0 || index >= (int)card.cells.size()) return;
    auto shelf = ShelfOf(card);
    float top = (index / shelf.n) * shelf.rh, bottom = top + shelf.rh;
    float height = card.view.Size().y / k_;
    if (top < card.scroll) Scroll(card, top);
    else if (bottom > card.scroll + height) Scroll(card, bottom - height);
}
void Desk::ClickBoxFile(Card& card, int cell, POINT p, WPARAM modifiers) {
    auto path = card.cells[cell].path;
    bool ctrl = (modifiers & MK_CONTROL) != 0, shift = (modifiers & MK_SHIFT) != 0;
    if (!ctrl && (!shift || fileBox_ != card.box)) boxAnchor_.clear();
    ULONGLONG now = GetTickCount64();
    bool open = !ctrl && !shift && (g_cfg.view.singleOpen || (lastBoxPath_ == path &&
        now - lastBoxClick_ <= GetDoubleClickTime() &&
        abs(p.x - lastBoxPoint_.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
        abs(p.y - lastBoxPoint_.y) <= GetSystemMetrics(SM_CYDOUBLECLK)));
    lastBoxPath_.clear();
    if (!ctrl) { selected_.clear(); anchor_.clear(); MarkSelection(); }
    if (open) {
        ClearBoxSelection();
        AppInfo app; app.exe = path; Launch(app); ClosePopup(); return;
    }
    if (shift && !boxAnchor_.empty()) {
        auto it = std::find_if(card.cells.begin(), card.cells.end(), [&](auto& q) { return q.path == boxAnchor_; });
        int at = it == card.cells.end() ? cell : (int)(it - card.cells.begin());
        if (!ctrl) boxSelection_.clear();
        for (int i = std::min(at, cell); i <= std::max(at, cell); ++i) boxSelection_.insert(card.cells[i].path);
    } else {
        if (!ctrl) boxSelection_.clear();
        if (!ctrl || !boxSelection_.erase(path)) boxSelection_.insert(path);
        boxAnchor_ = path;
    }
    if (!ctrl && !shift) { lastBoxClick_ = now; lastBoxPoint_ = p; lastBoxPath_ = path; }
    SyncFileFocus(); MarkBoxSelection();
    desktop::Activate(FileOwner());
}
void Desk::BoxFileMenu(int box, wstring path, POINT p) {
    if (!boxSelection_.contains(path)) {
        boxSelection_ = { path };
        selected_.clear(); anchor_.clear(); MarkSelection();
    }
    boxAnchor_ = path; lastBoxPath_.clear();
    SyncFileFocus(); MarkBoxSelection();
    FileAction(Selected(), p, fileBox_ == box ? box : -1);
}

void Desk::FileAction(const vector<wstring>& paths, POINT p, int box, const char* verb) {
    if (paths.empty() || desktop::Busy()) return;
    HWND owner = FileOwner();
    if (!owner) return;
    desktop::Activate(owner);
    POINT screen = p;
    if (remote_) GetCursorPos(&screen); else ClientToScreen(input_, &screen);
    int to = -1;
    auto action = desktop::FileCommand(owner, paths, screen, verb, &to, box);
    switch (action) {
    case desktop::Action::Open:
        for (auto& path : paths) { AppInfo app; app.exe = path; Launch(app); }
        ClosePopup(); return;
    case desktop::Action::Locate: {
        AppInfo app; app.exe = L"explorer.exe"; app.args = L"/select,\"" + paths.front() + L"\""; Launch(app); return;
    }
    case desktop::Action::Collect:
        if (to != box) { ClearBoxSelection(); MoveItems(paths, to); }
        return;
    case desktop::Action::Return: ReturnFiles(paths, box); return;
    case desktop::Action::Detach:
        if (auto* b = g_cfg.FindBox(box)) {
            auto before = b->items;
            Selection remove(paths.begin(), paths.end());
            if (std::erase_if(b->items, [&](auto& path) { return remove.contains(path) && !desktop::DesktopPath(path); }) &&
                !g_cfg.SaveBoxes()) b->items = std::move(before);
            ClearBoxSelection(); FillBoxes(box); Changed();
        }
        return;
    case desktop::Action::Recycle: RecycleItems(paths); return;
    case desktop::Action::Rename:
        RenameFile(paths.front(), paths);
        return;
    case desktop::Action::Failed:
        if (onNotify && g_cfg.style.island) onNotify(L"\xE7BA", L"无法完成操作，请打开文件所在位置查看", 0xFFE9B058);
        else MessageBoxW(owner, L"无法完成操作，请打开文件所在位置查看。", L"文件操作", MB_ICONWARNING);
        return;
    case desktop::Action::Done: RefreshItems(); return;
    }
}

bool Desk::BoxKey(WPARAM key) {
    if (fileBox_ < 0) return false;
    if (selecting_ || edit_ || press_ >= 0 || lift_.on || desktop::Busy()) return true;
    Card* card = nullptr;
    for (auto& c : cards_) if ((c.popup || c.gx >= 0) && c.kind == Boxes && c.box == fileBox_) card = &c;
    if (!card) { ClearBoxSelection(); return true; }
    if (key == VK_ESCAPE) { ClearBoxSelection(); ClosePopup(); return true; }
    lastBoxPath_.clear();
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    int current = 0;
    for (int i = 0; i < (int)card->cells.size(); ++i) if (card->cells[i].path == boxAnchor_) current = i;
    POINT p{ (LONG)(card->x + P(36)), (LONG)(card->y + P(50)) };
    if (!card->cells.empty()) {
        auto offset = card->cells[current].v.Offset();
        p.x += (LONG)offset.x; p.y += (LONG)(offset.y - P(card->scroll));
    }
    if (key == VK_F5) { RefreshItems(); return true; }
    if (ctrl && key == 'V') { PasteAt(p, fileBox_); return true; }
    if (ctrl && shift && key == 'N') {
        targetBox_ = fileBox_; requested_ = p;
        ClientToScreen(input_, &p); desktop::Popup(FileOwner(), p, true); return true;
    }
    auto paths = Shown(fileBox_);
    if (ctrl && key == 'A') {
        boxSelection_ = Selection(paths.begin(), paths.end()); MarkBoxSelection(); return true;
    }
    if (!card->cells.empty() && ((key >= VK_LEFT && key <= VK_DOWN) || key == VK_HOME || key == VK_END)) {
        int per = card->grid ? ShelfOf(*card).n : 3;
        int end = (int)card->cells.size() - 1;
        int next = std::clamp(key == VK_HOME ? 0 : key == VK_END ? end :
            current + (key == VK_LEFT ? -1 : key == VK_RIGHT ? 1 : key == VK_UP ? -per : per), 0, end);
        if (!shift) boxSelection_.clear();
        boxAnchor_ = card->cells[next].path;
        boxSelection_.insert(boxAnchor_); ShowCell(*card, next); MarkBoxSelection();
        return true;
    }
    std::erase_if(paths, [&](auto& path) { return !boxSelection_.contains(path); });
    if (paths.empty()) return true;
    if (key == VK_F2) RenameFile(paths.front(), paths);
    else if (key == VK_APPS || (shift && key == VK_F10)) FileAction(paths, p, fileBox_);
    else if (key == VK_RETURN && GetKeyState(VK_MENU) < 0) FileAction(paths, p, fileBox_, "properties");
    else if (key == VK_RETURN) {
        for (auto& path : paths) { AppInfo app; app.exe = path; Launch(app); }
        ClosePopup();
    }
    else if (ctrl && (key == 'C' || key == 'X')) FileAction(paths, p, fileBox_, key == 'C' ? "copy" : "cut");
    else if (key == VK_DELETE) FileAction(paths, p, fileBox_, "delete");
    return true;
}
