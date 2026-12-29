// Dock 本体。放大和位移写成表达式交给系统合成器计算，
// 程序只负责告诉它鼠标在哪，所以能跟上屏幕的刷新率，而 CPU 几乎不动。
#include "dock.h"
#include "dock_order.h"

using winrt::Windows::Foundation::TimeSpan;
extern bool g_test;
static TimeSpan Ms(int ms) { return std::chrono::duration_cast<TimeSpan>(std::chrono::milliseconds(ms)); }

enum { T_DWELL = 1, T_LEAVE, T_HOLD, T_PANEL, T_DRAG };

DockView::DockView(const MonitorInfo& m, bool main, Look look, DockEvents* ev) : mon_(m), main_(main), look_(look), ev_(ev) {
    static bool reg = [] {
        WNDCLASSW w{};
        w.hInstance = GetModuleHandleW(nullptr);
        w.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        w.lpfnWndProc = InputProc;
        w.lpszClassName = L"QiDockInput";
        RegisterClassW(&w);
        w.lpfnWndProc = DefWindowProcW;
        w.lpszClassName = L"QiDockVisual";
        RegisterClassW(&w);
        return true;
    }();
    (void)reg;
    auto& c = g_gfx.comp;
    ease_ = c.CreateCubicBezierEasingFunction({ .16f, 1.f }, { .3f, 1.f });
    soft_ = c.CreateCubicBezierEasingFunction({ .33f, 0.f }, { .2f, 1.f });
    W_ = m.rc.right - m.rc.left;
    H_ = (int)(360 * m.dpi / 96.f);
    // 两个窗口：一个只负责显示、鼠标可以穿透；一个看不见、只负责接鼠标。
    // 这样放大的图标不会挡住下面软件的点击。
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
    visual_ = CreateWindowExW(ex | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"QiDockVisual", L"", WS_POPUP,
        m.rc.left, m.rc.bottom - H_, W_, H_, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    input_ = CreateWindowExW(ex, L"QiDockInput", L"QiDock", WS_POPUP, m.rc.left, m.rc.bottom, 1, 1,
        nullptr, nullptr, GetModuleHandleW(nullptr), this);
    target_ = g_gfx.Target(visual_);
    auto root = c.CreateContainerVisual();
    root.Size({ (float)W_, (float)H_ });
    root.Clip(c.CreateInsetClip());
    target_.Root(root);
    slide_ = c.CreateContainerVisual();
    slide_.Offset({ 0, (float)H_, 0 });
    root.Children().InsertAtTop(slide_);
    p_ = c.CreatePropertySet();
    for (auto k : { L"M", L"Mag", L"L", L"Rt" }) p_.InsertScalar(k, 0);
    g_ = c.CreatePropertySet();
    g_.InsertScalar(L"GL", 0); g_.InsertScalar(L"GR", 0);
    ShowWindow(visual_, SW_SHOWNA);
}

DockView::~DockView() {
    for (auto& t : tiles_) Gfx::Free(t.thumb);
    glass_.Drop();
    if (target_) { target_.Root(nullptr); target_.Close(); }
    if (input_) { SetWindowLongPtrW(input_, GWLP_USERDATA, 0); DestroyWindow(input_); }
    if (visual_) DestroyWindow(visual_);
}

void DockView::Scalar(wuc::CompositionObject const& o, const wchar_t* prop, float v, int ms, int delay) {
    auto a = g_gfx.comp.CreateScalarKeyFrameAnimation();
    a.InsertKeyFrame(1, v, ease_);
    a.Duration(Ms(look_.animate ? std::max(ms, 1) : 1));
    if (look_.animate && delay) a.DelayTime(Ms(delay));
    o.StartAnimation(prop, a);
}

// 与 logic::Magnified 是同一个公式
std::wstring DockView::PosExpr(const wchar_t* x) const {
    wstring X = x, R = std::to_wstring(R_), d = L"Clamp(" + X + L"-p.M,-" + R + L"," + R + L")";
    return X + L"+p.Mag*" + std::to_wstring(logic::kAmp) + L"*(" + d + L"*0.5+" + std::to_wstring(R_ / (2 * logic::kPi)) +
        L"*Sin(" + std::to_wstring(logic::kPi / R_) + L"*" + d + L"))";
}

void DockView::Metrics(const vector<Item>& items) {
    s_ = mon_.dpi / 96.f;
    // 笔记本屏幕小一点，外接大屏大一点
    float want = g_cfg.size * s_ * (mon_.internal ? .9f : 1.f);
    float units = .5f;
    for (auto& i : items) units += i.kind == Item::Sep ? .46f : 1.30f;
    float maxw = W_ * .94f - logic::kAmp * 3 * want;
    // 比例按真机量的：间距 0.31、上下留白 0.33、左右留白 0.24（以图标边长为 1）。全部取偶数，静止时图标正好落在像素上
    auto even = [](float v) { return 2 * std::round(v / 2); };
    icon_ = std::max(2.f, 2 * std::floor(std::min(want, maxw / units) / 2));
    gap_ = even(icon_ * .30f);
    pad_ = std::round(icon_ * .33f);
    side_ = std::round(icon_ * .25f);
    sep_ = even(icon_ * .46f);
    margin_ = std::round(6 * s_);
    R_ = (icon_ + gap_) * 2.5f;
    base_ = H_ - margin_ - pad_;
}

void DockView::BuildSkin() {
    auto& c = g_gfx.comp;
    ClosePanel();
    glass_.Drop();
    slide_.Children().RemoveAll();
    cells_.clear();
    panel_ = nullptr; hot_ = x_ = nullptr;
    label_ = nullptr; labelFor_ = -1;
    float h = icon_ + 2 * pad_, top = H_ - margin_ - h, rad = std::round(icon_ * .24f + side_), sh = std::round(26 * s_);   // 外圆角 = 图标圆角 + 间距，两条弧线才平行
    g_.StartAnimation(L"GL", g_gfx.Expr(PosExpr(L"p.L"), { { L"p", p_ } }));
    g_.StartAnimation(L"GR", g_gfx.Expr(PosExpr(L"p.Rt"), { { L"p", p_ } }));

    glass_.Build(visual_, g_, (float)W_, top, h, rad, s_, look_);
    slide_.Children().InsertAtTop(glass_.root);

    skin_ = c.CreateSpriteVisual();
    auto nine = c.CreateNineGridBrush();
    nine.Source(g_gfx.Brush(MakeSkin(s_, rad, h, sh, look_.dark, look_.solid ? .92f : g_gfx.dc ? 0.f : .35f, .10f)));
    nine.SetInsets(sh + rad + 1);
    skin_.Brush(nine);
    skin_.Offset({ 0, top - sh, 0 });
    skin_.Size({ 0, h + 2 * sh });
    auto sx = std::to_wstring(sh);
    skin_.StartAnimation(L"Offset.X", g_gfx.Expr(L"g.GL-" + sx, { { L"g", g_ } }));
    skin_.StartAnimation(L"Size.X", g_gfx.Expr(L"g.GR-g.GL+2*" + sx, { { L"g", g_ } }));
    slide_.Children().InsertAtTop(skin_);

    layer_ = c.CreateContainerVisual();
    slide_.Children().InsertAtTop(layer_);

    // 所有图标共享两张小贴图。前台用短横，后台仍用圆点，不改变任何图标的间距。
    dotSize_ = 2 * std::max(2, (int)std::round(icon_ * .045f));
    activeWidth_ = std::max(dotSize_, 2 * (int)std::round(icon_ * .14f));
    dotBrush_ = g_gfx.Brush(MakeDot(dotSize_, look_.dark));
    activeBrush_ = g_gfx.Brush(MakeRound(activeWidth_, dotSize_, dotSize_ / 2.f, look_.dark ? 0xFF86CFFF : 0xFF146BE3));
    dropBrush_ = g_gfx.Brush(MakeRound((int)icon_, (int)icon_, icon_ * .23f, look_.dark ? 0x4486CFFF : 0x30146BE3));
}

static wstring IdOf(const Item& i) {
    switch (i.kind) {
    case Item::Start: return L"<start>";
    case Item::Search: return L"<search>";
    case Item::Sep: return L"<sep>";
    case Item::Trash: return L"<trash>";
    case Item::Studio: return L"<studio>";
    case Item::Tray: return L"<tray>";
    case Item::Calendar: return L"<day>" + std::to_wstring(i.pinned) + i.app.name;
    default: return i.app.key;
    }
}

DockView::Cell DockView::MakeCell(const Item& it) {
    auto& c = g_gfx.comp;
    Cell x;
    x.id = IdOf(it);
    x.kind = it.kind;
    x.ps = c.CreatePropertySet();
    x.ps.InsertScalar(L"C", 0);
    x.cell = c.CreateContainerVisual();
    x.cell.Offset({ 0, base_, 0 });
    auto pos = c.CreateExpressionAnimation(PosExpr(L"i.C"));
    pos.SetReferenceParameter(L"p", p_);
    pos.SetReferenceParameter(L"i", x.ps);
    x.cell.StartAnimation(L"Offset.X", pos);

    if (it.kind == Item::Sep) {
        auto line = c.CreateSpriteVisual();
        float w = std::max(1.f, std::round(s_));
        line.Size({ w, icon_ });
        line.Offset({ -std::floor(w / 2), -icon_, 0 });
        line.Brush(c.CreateColorBrush(look_.dark ? winrt::Windows::UI::Color{ 46, 255, 255, 255 } : winrt::Windows::UI::Color{ 40, 0, 0, 0 }));
        x.cell.Children().InsertAtTop(line);
        layer_.Children().InsertAtTop(x.cell);
        return x;
    }
    // 两份图：静止时用一比一的，像素对齐、最锐利；放大时换成按最大尺寸画的那份
    x.hop = c.CreateContainerVisual();
    wstring R = std::to_wstring(R_);
    wstring sc = L"1+p.Mag*" + std::to_wstring(logic::kAmp / 2) + L"*(1+Cos(" + std::to_wstring(logic::kPi / R_) + L"*Clamp(i.C-p.M,-" + R + L"," + R + L")))";
    auto pic = [&](int px, const wstring& op) {
        Bitmap32 bmp = MakeIcon(it, px);
        float k = icon_ / px, side = bmp.w * k, m = (side - icon_) / 2;
        auto spr = c.CreateSpriteVisual();
        spr.Size({ side, side });
        spr.Offset({ -side / 2, -side + m, 0 });
        spr.Brush(g_gfx.Brush(bmp));
        if (!x.icon) x.icon = spr.Brush();  // 预览复用已经上传的高清图标
        spr.StartAnimation(L"Opacity", g_gfx.Expr(op, { { L"p", p_ }, { L"i", x.ps } }));
        x.hop.Children().InsertAtTop(spr);
    };
    pic((int)std::ceil(icon_ * (1 + logic::kAmp)), L"(" + sc + L")>1.004?1:0");
    pic((int)icon_, L"1-Clamp((" + sc + L"-1.004)*25,0,1)");
    x.scaler = c.CreateContainerVisual();
    x.scaler.Children().InsertAtTop(x.hop);
    auto se = c.CreateExpressionAnimation(L"Vector3(" + sc + L"," + sc + L",1)");
    se.SetReferenceParameter(L"p", p_);
    se.SetReferenceParameter(L"i", x.ps);
    x.scaler.StartAnimation(L"Scale", se);
    x.cell.Children().InsertAtTop(x.scaler);

    auto marker = [&](int width, const wuc::CompositionBrush& brush) {
        auto v = c.CreateSpriteVisual();
        v.Size({ (float)width, (float)dotSize_ });
        v.Offset({ -width / 2.f, std::round((pad_ - dotSize_) / 2) - 1, 0 });
        v.Brush(brush);
        v.Opacity(0);
        x.cell.Children().InsertAtTop(v);
        return v;
    };
    x.glow = marker(dotSize_, dotBrush_);
    x.indicator = marker(activeWidth_, activeBrush_);
    layer_.Children().InsertAtTop(x.cell);
    return x;
}

void DockView::Layout(bool animate) {
    float total = 0;
    auto adv = [&](Item::Kind k) { return k == Item::Sep ? sep_ : icon_ + gap_; };
    for (auto& c : cells_) total += adv(c.kind);
    float x = std::round((W_ - total) / 2);
    float l = x - side_ + gap_ / 2, r = x + total + side_ - gap_ / 2;
    auto put = [&](wuc::CompositionPropertySet const& ps, const wchar_t* n, float v, bool an) {
        if (an) Scalar(ps, n, v, 380);
        else { ps.StopAnimation(n); ps.InsertScalar(n, v); }
    };
    if (l != left_ || r != right_) { put(p_, L"L", l, animate); put(p_, L"Rt", r, animate); }
    left_ = l; right_ = r;
    for (auto& c : cells_) {
        float a = adv(c.kind), t = x + a / 2;
        if (t != c.c) put(c.ps, L"C", t, animate && c.c != 0);
        c.c = t;
        x += a;
    }
    PlaceInput();
}

void DockView::Sync(const vector<Item>& items) {
    // 只要拖动中的图标列表变了，就取消预览，不把这次移动交给另一个应用。
    if (drag_ && !std::equal(items_.begin(), items_.end(), items.begin(), items.end(),
        [](const Item& a, const Item& b) { return IdOf(a) == IdOf(b); })) FinishDrag();
    // 按住鼠标期间窗口可能退出。原下标失效或已经换成别的应用时，取消这次点击。
    if (!drag_ && press_ >= 0 && (press_ >= (int)items.size() || press_ >= (int)items_.size()
        || IdOf(items[press_]) != IdOf(items_[press_]))) press_ = -1;
    auto same = [&](int i) {
        return i >= 0 && i < (int)items.size() && i < (int)items_.size() && IdOf(items[i]) == IdOf(items_[i]);
    };
    if (!same(wantPanel_)) { KillTimer(input_, T_PANEL); wantPanel_ = -1; }
    if (!same(panelFor_) && panelFor_ >= 0) ClosePanel();
    // 前台切换会改变系统枚举顺序。相同的一组窗口在预览打开时保持原位。
    vector<HWND> order;
    if (panelFor_ >= 0) order = items_[panelFor_].wins;
    bool refreshPanel = panelFor_ >= 0 && items[panelFor_].wins != order;
    if (refreshPanel) {
        auto& nextWins = items[panelFor_].wins;
        if (std::is_permutation(order.begin(), order.end(), nextWins.begin(), nextWins.end())) refreshPanel = false;
    }
    float before = icon_;
    bool first = cells_.empty();
    Metrics(items);
    if (first || icon_ != before) { BuildSkin(); left_ = right_ = 0; first = true; }

    vector<Cell> next;
    next.reserve(items.size());
    bool changed = cells_.size() != items.size();
    int n = 0;
    for (auto& it : items) {
        auto id = IdOf(it);
        auto f = std::find_if(cells_.begin(), cells_.end(), [&](Cell& c) { return c.id == id; });
        if (f != cells_.end()) {
            if (f - cells_.begin() != n) changed = true;
            next.push_back(*f);
        } else {
            changed = true;
            next.push_back(MakeCell(it));
            auto& c = next.back();
            if (c.hop && look_.animate) {        // 新图标从底下弹出来；首次出现时依次弹出
                auto a = g_gfx.comp.CreateVector3KeyFrameAnimation();
                a.InsertKeyFrame(0, { .6f, .6f, 1 });
                a.InsertKeyFrame(1, { 1, 1, 1 }, ease_);
                a.Duration(Ms(260));
                a.DelayBehavior(wuc::AnimationDelayBehavior::SetInitialValueBeforeDelay);
                if (first) a.DelayTime(Ms(std::min(n, 10) * 12));
                c.hop.StartAnimation(L"Scale", a);
            }
        }
        auto& c = next.back();
        bool run = !it.wins.empty();
        if (c.glow && (run != c.running || it.active != c.active)) {
            g_gfx.Fade(c.glow, run && !it.active ? 1.f : 0.f, 130);
            g_gfx.Fade(c.indicator, it.active ? 1.f : 0.f, 130);
            c.running = run; c.active = it.active;
        }
        n++;
    }
    for (auto& c : cells_)
        if (std::none_of(next.begin(), next.end(), [&](Cell& k) { return k.id == c.id; })) layer_.Children().Remove(c.cell);
    cells_ = std::move(next);
    items_ = items;
    std::erase_if(titles_, [&](const WindowCaption& e) {
        return std::none_of(items_.begin(), items_.end(), [&](const Item& item) {
            return std::find(item.wins.begin(), item.wins.end(), e.win) != item.wins.end();
        });
    });
    if (panelFor_ >= 0 && !refreshPanel) items_[panelFor_].wins = std::move(order);
    if (changed || first) Layout(!first);
    if (panelFor_ >= 0 && (refreshPanel || changed || first)) OpenPanel(panelFor_, page_);
}

int DockView::Hit(float x) const {
    for (size_t i = 0; i < cells_.size(); i++)
        if (cells_[i].kind != Item::Sep && std::abs(x - cells_[i].c) <= (icon_ + gap_) / 2) return (int)i;
    return -1;
}

int DockView::DropIndex(POINT p) const {
    if (cells_.empty() || p.x < left_ - gap_ || p.x > right_ + gap_ ||
        p.y < HoverTop() - 16 * s_ || p.y > H_ + 6 * s_) return -1;
    // 用原始槽位判断落点，避免移动动画改变命中位置后反复跳格。
    int i = 0;
    while (i + 1 < (int)cells_.size() && p.x >= (cells_[i].c + cells_[i + 1].c) / 2) ++i;
    return i;
}

void DockView::StartDrag() {
    SetCapture(input_);
    if (GetCapture() != input_) { press_ = -1; return; }
    drag_ = true;
    SetLabel(-1);
    ClosePanel();
    g_gfx.Spring(p_, L"Mag", 0.f, 1, 42);
    auto& comp = g_gfx.comp;
    dropSlot_ = comp.CreateSpriteVisual();
    dropSlot_.Size({ icon_, icon_ });
    dropSlot_.Brush(dropBrush_);
    auto line = comp.CreateSpriteVisual();
    line.Size({ (float)activeWidth_, (float)dotSize_ });
    line.Offset({ (icon_ - activeWidth_) / 2, icon_ + std::round((pad_ - dotSize_) / 2) - 1, 0 });
    line.Brush(activeBrush_);
    dropSlot_.Children().InsertAtTop(line);
    slide_.Children().InsertAtTop(dropSlot_);
    heldIcon_ = comp.CreateSpriteVisual();
    float side = std::round(icon_ * 1.34f);  // 沿用已上传的大图，含四周阴影
    heldIcon_.Size({ side, side });
    heldIcon_.Brush(cells_[press_].icon);
    cells_[press_].cell.Opacity(0);
    slide_.Children().InsertAtTop(heldIcon_);
    dropIndex_ = -2;
    if (!g_test) SetTimer(input_, T_DRAG, 32, nullptr);
}

void DockView::MoveDrag(POINT p) {
    int target = DropIndex(p);
    float half = heldIcon_.Size().x / 2;
    heldIcon_.Offset({ p.x - half, base_ - .72f * icon_ - half, 0 });
    if (target == dropIndex_) return;
    int prior = dropIndex_ < 0 ? press_ : dropIndex_;
    dropIndex_ = target;
    heldIcon_.Opacity(target < 0 ? .42f : 1.f);
    dropSlot_.Opacity(target < 0 ? 0.f : 1.f);
    int at = target < 0 ? press_ : target;
    float step = icon_ + gap_;
    // 只让刚跨过的邻居让位，其他图标继续各自的动画。松手前保留原始坐标和顺序。
    for (int i = std::min(prior, at); i <= std::max(prior, at); ++i) {
        if (i == press_) continue;
        auto shift = [&](int slot) { return i > press_ && i <= slot ? -step : i < press_ && i >= slot ? step : 0.f; };
        if (shift(prior) != shift(at)) Scalar(cells_[i].ps, L"C", cells_[i].c + shift(at), 130);
    }
    dropCenter_ = cells_[at].c;
    if (cells_[at].kind == Item::Sep) dropCenter_ += (at < press_ ? 1 : -1) * (step - sep_) / 2;
    dropSlot_.Offset({ dropCenter_ - icon_ / 2, base_ - icon_, 0 });
}

void DockView::FinishDrag(int to) {
    if (!drag_) return;
    int from = press_, at = dropIndex_ < 0 ? press_ : dropIndex_;
    drag_ = false;
    press_ = dropIndex_ = -1;
    KillTimer(input_, T_DRAG);
    if (GetCapture() == input_) ReleaseCapture();
    slide_.Children().Remove(heldIcon_);
    slide_.Children().Remove(dropSlot_);
    heldIcon_ = dropSlot_ = nullptr;
    auto& slot = cells_[from];
    slot.cell.Opacity(1);
    slot.ps.StopAnimation(L"C");
    slot.ps.InsertScalar(L"C", dropCenter_);
    if (to < 0 || to == from || !ev_->OnReorder(from, to)) {
        for (int i = std::min(from, at); i <= std::max(from, at); ++i)
            Scalar(cells_[i].ps, L"C", cells_[i].c, 140);
    }
    POINT cursor{};
    if (!g_test && (!GetCursorPos(&cursor) || WindowFromPoint(cursor) != input_)) SetHover(false);
    else if (hover_) g_gfx.Spring(p_, L"Mag", 1.f, 1, 48);
}

void DockView::SetLabel(int i) {
    wstring t;
    if (i >= 0 && i < (int)items_.size()) {
        auto& it = items_[i];
        switch (it.kind) {
        case Item::Start: t = L"开始"; break;
        case Item::Search: t = g_cfg.style.customPanels ? L"搜索" : L"Windows 搜索  (Win + S)"; break;
        case Item::Trash: t = L"回收站"; break;
        case Item::Studio: t = L"桌面工作台"; break;
        case Item::Tray: t = L"后台图标"; break;
        case Item::Calendar: t = L"日历和通知"; break;
        default: t = it.app.name; break;
        }
    }
    if (i == labelFor_ && t == labelText_) return;
    labelFor_ = i; labelText_ = t;
    auto& c = g_gfx.comp;
    if (t.empty()) { if (label_) Scalar(label_, L"Opacity", 0, 120); return; }
    auto& b = cells_[i].label;
    if (!b.brush || b.text != t) b.Set(t, MakeLabel(t, s_, look_.dark));
    bool fresh = !label_;
    if (fresh) { label_ = c.CreateSpriteVisual(); label_.Opacity(0); slide_.Children().InsertAtTop(label_); }
    label_.Size(b.size);
    label_.Brush(b.brush);
    label_.Offset({ 0, base_ - icon_ * (1 + logic::kAmp) - b.size.y - s_, 0 });
    auto e = c.CreateExpressionAnimation(L"Clamp(Floor(" + PosExpr(L"i.C") + L"-" + std::to_wstring(b.size.x / 2.f)
        + L"),0," + std::to_wstring(std::max(0.f, W_ - b.size.x)) + L")");
    e.SetReferenceParameter(L"p", p_);
    e.SetReferenceParameter(L"i", cells_[i].ps);
    label_.StartAnimation(L"Offset.X", e);
    Scalar(label_, L"Opacity", 1, 120);
}

void DockView::SetHover(bool on) {
    if (hover_ == on) return;
    hover_ = on;
    g_gfx.Spring(p_, L"Mag", on ? 1.f : 0.f, 1, on ? 46 : 58);
    if (!on) { SetLabel(-1); ClosePanel(false); if (edge_) SetTimer(input_, T_LEAVE, 380, nullptr); }
    else KillTimer(input_, T_LEAVE);
    PlaceInput();
}

// ---- 窗口预览：鼠标停在图标上，弹出这个软件所有窗口的实时画面 ----
const DockView::Caption& DockView::Title(HWND win, int limit, const wstring& fallback) {
    // 只保留近期两页的文字图层。每次都读取当前标题，名称或可用宽度变化时重新绘制。
    auto text = WindowTitle(win);
    if (text.empty()) text = fallback;
    auto found = std::find_if(titles_.begin(), titles_.end(), [&](const auto& entry) { return entry.win == win; });
    if (found == titles_.end()) {
        if (titles_.size() >= 2 * logic::PreviewPage::capacity) titles_.erase(titles_.begin());
        titles_.push_back({ win, limit, {} });
        found = titles_.end() - 1;
    }
    if (!found->image.brush || found->image.text != text || found->limit != limit) {
        found->image.Set(text, MakeText(text, 11.5f * s_, FW_MEDIUM, look_.dark ? 0xF0F0F2F4 : 0xE6141A1E, limit));
        found->limit = limit;
    }
    return found->image;
}

void DockView::OpenPanel(int i, int requested) {
    if (i < 0 || i >= (int)items_.size() || items_[i].wins.empty()) { ClosePanel(); return; }
    bool replace = panelFor_ >= 0;
    ClosePanel(false);  // 先换好内容，再一次调整输入区域，翻页时不把鼠标赶出预览
    auto& it = items_[i];
    auto& c = g_gfx.comp;
    auto page = logic::Preview((int)it.wins.size(), requested);
    page_ = page.index;
    auto first = it.wins.begin() + page.start;
    vector<HWND> ws(first, first + page.count);
    float pad = 10 * s_, th = 120 * s_, head = 28 * s_, total;
    vector<float> tw;
    // 多窗口时可能需要多轮缩放，一次读完窗口尺寸，后面只做数值计算。
    vector<SIZE> sources;
    for (HWND h : ws) {
        RECT r = FrameRect(h);
        WINDOWPLACEMENT wp{ sizeof wp };
        if (IsIconic(h) && GetWindowPlacement(h, &wp)) {
            r = wp.rcNormalPosition;
            HTHUMBNAIL q{}; SIZE z{};
            if (SUCCEEDED(DwmRegisterThumbnail(visual_, h, &q))) {
                DwmQueryThumbnailSourceSize(q, &z);
                DwmUnregisterThumbnail(q);
            }
            if (z.cx > 0 && z.cy > 0) r = { 0, 0, z.cx, z.cy };
        }
        sources.push_back({ std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top) });
    }
    if (page.pages > 1) {
        // 翻到不足八个窗口的尾页，预览框仍停在鼠标下，不会突然收起。
        float width = std::max(1.f, std::min(168 * s_, (W_ * .94f - pad) / logic::PreviewPage::capacity - pad));
        tw.assign(ws.size(), width);
        th = std::min(th, width);
        total = pad + logic::PreviewPage::capacity * (pad + width);
    } else for (;;) {
        tw.clear();
        total = pad;
        for (auto size : sources) {
            float asp = (float)size.cx / size.cy;
            tw.push_back(std::clamp(asp * th, th * .75f, th * 1.8f));
            total += tw.back() + pad;
        }
        if (total <= W_ * .94f || th < 1) break;
        th *= .88f;
    }
    float ph = head + th + pad + (page.pages > 1 ? 22 * s_ : 0);
    float left = std::clamp(cells_[i].c - total / 2, 8 * s_, std::max(8 * s_, W_ - total - 8 * s_));
    float top = base_ - icon_ * (1 + logic::kAmp) - ph - 9 * s_;
    panelRc_ = { (LONG)left, (LONG)top, (LONG)(left + total), (LONG)(top + ph) };

    panel_ = c.CreateContainerVisual();
    panel_.Size({ total, ph });
    panel_.Offset({ left, top, 0 });
    panel_.CenterPoint({ cells_[i].c - left, ph, 0 });
    float rad = 20 * s_, sh = std::round(46 * s_);
    auto back = c.CreateSpriteVisual();
    back.Size({ total, ph });
    if (look_.solid) back.Brush(c.CreateColorBrush(look_.dark ? winrt::Windows::UI::Color{ 255, 35, 36, 40 }
                                                            : winrt::Windows::UI::Color{ 255, 244, 245, 247 }));
    else back.Brush(c.CreateHostBackdropBrush());
    auto clip = c.CreateRectangleClip();
    clip.Right(total); clip.Bottom(ph);
    float2 rr{ rad, rad };
    clip.TopLeftRadius(rr); clip.TopRightRadius(rr); clip.BottomLeftRadius(rr); clip.BottomRightRadius(rr);
    back.Clip(clip);
    panel_.Children().InsertAtTop(back);
    auto skin = c.CreateSpriteVisual();
    if (!previewSkin_ || previewHeight_ != ph) {
        auto nine = c.CreateNineGridBrush();
        nine.Source(g_gfx.Brush(MakeSkin(s_, rad, ph, sh, look_.dark, look_.dark ? .50f : .55f, .14f)));
        nine.SetInsets(sh + rad + 1);
        previewSkin_ = nine;
        previewHeight_ = ph;
    }
    skin.Brush(previewSkin_);
    skin.Offset({ -sh, -sh, 0 });
    skin.Size({ total + 2 * sh, ph + 2 * sh });
    panel_.Children().InsertAtTop(skin);
    if (page.pages > 1) {
        auto t = L"滚轮翻页   " + std::to_wstring(page.index + 1) + L" / " + std::to_wstring(page.pages)
            + L"     共 " + std::to_wstring(it.wins.size()) + L" 个窗口";
        auto b = MakeText(t, 11.5f * s_, FW_MEDIUM, look_.dark ? 0xF0F0F2F4 : 0xE6141A1E, (int)total);
        auto hint = c.CreateSpriteVisual();
        hint.Size({ (float)b.w, (float)b.h });
        hint.Brush(g_gfx.Brush(b));
        hint.Offset({ std::round((total - b.w) / 2), std::round(ph - 15 * s_ - b.h / 2.f), 0 });
        panel_.Children().InsertAtTop(hint);
    }
    hot_ = c.CreateSpriteVisual();
    hot_.Opacity(0);
    if (!previewHot_) {
        auto hover = c.CreateNineGridBrush();
        int inset = (int)std::ceil(11 * s_);
        hover.Source(g_gfx.Brush(MakeRound(2 * inset + 2, 2 * inset + 2, 11 * s_, look_.dark ? 0x38FFFFFF : 0x80FFFFFF)));
        hover.SetInsets((float)inset);
        previewHot_ = hover;
    }
    hot_.Brush(previewHot_);
    panel_.Children().InsertAtTop(hot_);

    float x = pad;
    for (size_t k = 0; k < ws.size(); k++) {
        Tile t{ ws[k], { (LONG)x, (LONG)head, (LONG)(x + tw[k]), (LONG)(head + th) } };
        GetWindowThreadProcessId(t.win, &t.pid);
        auto name = c.CreateSpriteVisual();
        const auto& tb = Title(ws[k], std::max(1, (int)(tw[k] - 4 * s_)), it.app.name);
        name.Size(tb.size);
        name.Offset({ std::round(x + 2 * s_), std::round((head - tb.size.y) / 2 + s_), 0 });
        name.Brush(tb.brush);
        panel_.Children().InsertAtTop(name);

        auto box = c.CreateContainerVisual();
        box.Offset({ (float)t.rc.left, (float)t.rc.top, 0 });
        box.Size({ tw[k], th });
        auto cl = c.CreateRectangleClip();
        cl.Right(tw[k]); cl.Bottom(th);
        float2 r2{ 8 * s_, 8 * s_ };
        cl.TopLeftRadius(r2); cl.TopRightRadius(r2); cl.BottomLeftRadius(r2); cl.BottomRightRadius(r2);
        box.Clip(cl);
        auto under = c.CreateSpriteVisual();
        under.Size({ tw[k], th });
        under.Brush(c.CreateColorBrush(look_.dark ? winrt::Windows::UI::Color{ 20, 255, 255, 255 } : winrt::Windows::UI::Color{ 12, 0, 0, 0 }));
        box.Children().InsertAtTop(under);
        auto ic = c.CreateSpriteVisual();            // 最小化后系统可能不给画面，这时显示图标
        float is = 60 * s_;
        ic.Size({ is, is });
        ic.Offset({ (tw[k] - is) / 2, (th - is) / 2, 0 });
        ic.Brush(cells_[i].icon);
        box.Children().InsertAtTop(ic);
        {
            LONG rw = sources[k].cx, rh = sources[k].cy;
            float f = std::min(tw[k] / rw, th / rh);
            SIZE sz{ std::max(1L, (LONG)(rw * f + .5f)), std::max(1L, (LONG)(rh * f + .5f)) };
            t.thumb = g_gfx.MakeThumb(visual_, ws[k], { 0, 0, rw, rh }, sz);
            if (t.thumb.visual) {
                t.thumb.visual.Offset({ std::floor((tw[k] - sz.cx) / 2), std::floor((th - sz.cy) / 2), 0 });
                box.Children().InsertAtTop(t.thumb.visual);
            }
        }
        panel_.Children().InsertAtTop(box);
        tiles_.push_back(t);
        x += tw[k] + pad;
    }
    x_ = c.CreateSpriteVisual();
    int xs = (int)(20 * s_);
    if (!previewClose_) {
        auto xt = MakeText(L"\xE8BB", 8.5f * s_, FW_SEMIBOLD, 0xFFFFFFFF, xs, L"Segoe Fluent Icons");
        auto button = [&](uint32_t color) {
            auto xb = MakeRound(xs, xs, xs / 2.f, color);
            Blit(xb, xt, (xs - xt.w) / 2, (xs - xt.h) / 2);
            return g_gfx.Brush(xb);
        };
        previewClose_ = button(0xDA202428);
        previewCloseHot_ = button(0xFFC42B36);
    }
    x_.Size({ (float)xs, (float)xs });
    x_.Brush(previewClose_);
    x_.Opacity(0);
    panel_.Children().InsertAtTop(x_);

    slide_.Children().InsertAtTop(panel_);
    if (!replace && look_.animate) { panel_.Opacity(0); g_gfx.Fade(panel_, 1, 85); }
    panelFor_ = i;
    hotTile_ = -1;
    hotClose_ = false;
    if (label_) g_gfx.Fade(label_, 0, 80);
    PlaceInput();
    POINT cursor{};
    if (GetCursorPos(&cursor)) HighlightTile({ cursor.x - mon_.rc.left, cursor.y - mon_.rc.bottom + H_ });
}

void DockView::ClosePanel(bool place) {
    pressedTile_ = nullptr;
    page_ = wheel_ = 0;
    KillTimer(input_, T_PANEL);
    wantPanel_ = -1;
    if (panelFor_ < 0) return;
    for (auto& t : tiles_) Gfx::Free(t.thumb);       // 关掉就立刻释放，不留在后台耗显存
    tiles_.clear();
    if (panel_) slide_.Children().Remove(panel_);
    panel_ = nullptr; hot_ = x_ = nullptr;
    panelFor_ = hotTile_ = -1;
    labelFor_ = -1; labelText_.clear();
    if (place) PlaceInput();
}

int DockView::PanelHit(POINT p, bool* close) const {
    if (close) *close = false;
    if (panelFor_ < 0) return -1;
    p.x -= panelRc_.left; p.y -= panelRc_.top;
    for (int i = 0; i < (int)tiles_.size(); i++) {
        RECT r = tiles_[i].rc;
        r.top = 0;
        if (!PtInRect(&r, p)) continue;
        if (close) *close = p.x > r.right - 26 * s_ && p.y > tiles_[i].rc.top && p.y < tiles_[i].rc.top + 26 * s_;
        return i;
    }
    return -1;
}
void DockView::HighlightTile(POINT p) {
    bool close = false;
    int tile = PanelHit(p, &close);
    if (hotClose_ != close) {
        hotClose_ = close;
        x_.Brush(close ? previewCloseHot_ : previewClose_);
    }
    if (tile == hotTile_) return;
    hotTile_ = tile;
    if (tile >= 0) {
        auto& r = tiles_[tile].rc;
        int o = (int)(5 * s_);
        hot_.Size({ (float)(r.right - r.left + 2 * o), r.bottom + o - 3 * s_ });
        hot_.Offset({ (float)(r.left - o), 3 * s_, 0 });
        x_.Offset({ r.right - 24 * s_, r.top + 4 * s_, 0 });
    }
    hot_.Opacity(tile < 0 ? 0.f : 1.f);
    x_.Opacity(tile < 0 ? 0.f : 1.f);
}

void DockView::RefreshBehind() {
    if (visible_) glass_.SetBehind(mon_, mon_.rc.bottom - margin_ - icon_ - 2 * pad_, wins_);
}

void DockView::Show(bool on) {
    if (on == visible_) return;
    if (!on && drag_) FinishDrag();
    visible_ = on;
    RefreshBehind();
    if (on) g_gfx.Spring(slide_, L"Offset.Y", 0, .95f, 66);
    else {
        auto a = g_gfx.comp.CreateScalarKeyFrameAnimation();
        a.InsertKeyFrame(1, icon_ + 2 * pad_ + margin_ + 30 * s_, soft_);
        a.Duration(Ms(look_.animate ? 260 : 1));
        slide_.StartAnimation(L"Offset.Y", a);
        SetTimer(input_, T_HOLD, 300, nullptr);      // 藏好之后再松开后面的画面
    }
    if (on) Raise();
    else if (hover_) SetHover(false);
    PlaceInput();
}

LONG DockView::HoverTop() const {
    return (LONG)(base_ - icon_ * (1 + logic::kAmp));
}

// 预览和 Dock 宽度通常不同。只接收两块实际区域与中间相交的过道，空角留给下层窗口。
void DockView::ShapeInput(RECT dock, RECT bounds) {
    if (!visible_ || !hover_ || panelFor_ < 0) {
        if (!IsRectEmpty(&maskedDock_) && SetWindowRgn(input_, nullptr, FALSE)) maskedDock_ = maskedPanel_ = {};
        return;
    }
    if (EqualRect(&maskedPanel_, &panelRc_) && EqualRect(&maskedDock_, &dock)) return;
    auto region = [&](RECT r) {
        OffsetRect(&r, -bounds.left, -bounds.top);
        return CreateRectRgnIndirect(&r);
    };
    HRGN shape = region(dock);
    if (!shape) return;
    auto add = [&](RECT r) {
        if (IsRectEmpty(&r)) return true;
        HRGN part = region(r);
        if (!part) return false;
        int rc = CombineRgn(shape, shape, part, RGN_OR);
        DeleteObject(part);
        return rc != ERROR;
    };
    RECT bridge{ std::max(dock.left, panelRc_.left), panelRc_.bottom,
                 std::min(dock.right, panelRc_.right), dock.top };
    if (add(panelRc_) && add(bridge) && SetWindowRgn(input_, shape, FALSE)) {
        maskedPanel_ = panelRc_;
        maskedDock_ = dock;   // SetWindowRgn 成功后区域由窗口持有
    } else DeleteObject(shape);
}

void DockView::PlaceInput() {
    RECT r;
    if (full_ && !visible_) { ShowWindow(input_, SW_HIDE); return; }
    float h = icon_ + 2 * pad_ + margin_;
    if (!visible_) r = { (LONG)left_, H_ - 2, (LONG)right_, H_ };          // 藏起来时只留底边两像素感应鼠标
    else if (hover_) {
        float ex = logic::kAmp * R_ / 2;
        r = { (LONG)(left_ - ex), HoverTop(), (LONG)(right_ + ex), H_ };
    } else r = { (LONG)left_, (LONG)(H_ - h), (LONG)right_, H_ };
    RECT dock = r;
    if (visible_ && hover_ && panelFor_ >= 0) UnionRect(&r, &dock, &panelRc_);
    // 刚收起预览时，只保留原窗口中 Dock 的响应区域。下次移出或布局更新时再恢复普通窗口。
    // 清掉预览记录，保证重新打开同一组窗口也会重建命中区域。
    if (visible_ && hover_ && panelFor_ < 0 && !IsRectEmpty(&maskedPanel_) && EqualRect(&dock, &maskedDock_)) {
        RECT previous;
        UnionRect(&previous, &maskedDock_, &maskedPanel_);
        RECT clip = dock;
        OffsetRect(&clip, -previous.left, -previous.top);
        if (auto onlyDock = CreateRectRgnIndirect(&clip)) {
            if (SetWindowRgn(input_, onlyDock, FALSE)) { maskedPanel_ = {}; return; }
            DeleteObject(onlyDock);
        }
    }
    ShapeInput(dock, r);
    SetWindowPos(input_, HWND_TOPMOST, mon_.rc.left + r.left, mon_.rc.bottom - H_ + r.top, r.right - r.left, r.bottom - r.top,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void DockView::Raise() {
    SetWindowPos(visual_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (!(full_ && !visible_)) SetWindowPos(input_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void DockView::Evaluate(const vector<HWND>& wins) {
    wins_ = wins;
    HWND fg = GetForegroundWindow();
    RECT pill{ mon_.rc.left + (LONG)left_, mon_.rc.bottom - (LONG)(icon_ + 2 * pad_ + margin_), mon_.rc.left + (LONG)right_, mon_.rc.bottom };
    covered_ = false;
    bool full = false;
    for (HWND h : wins) {
        if (IsIconic(h)) continue;
        RECT r = FrameRect(h), x;
        if (IntersectRect(&x, &r, &pill)) covered_ = true;
        // 全屏游戏或视频：盖满整块屏幕，而且没有标题栏
        if (h == fg && r.left <= mon_.rc.left && r.top <= mon_.rc.top && r.right >= mon_.rc.right && r.bottom >= mon_.rc.bottom
            && !IsZoomed(h) && (GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) full = true;
    }
    if (full != full_) { full_ = full; if (full) { edge_ = false; hold_ = 0; } }
    ULONGLONG now = GetTickCount64();
    bool want = menu_ || (!full_ && (hover_ || drag_ || edge_ || now < hold_ || (main_ && (g_cfg.alwaysShow || !covered_))));
    if (taskbar::Revealed()) want = false;
    if (want != visible_) Show(want);
    else { RefreshBehind(); PlaceInput(); }
}

POINT DockView::Above(int i) const {              // 图标正上方，弹出的东西放这里
    return { mon_.rc.left + (LONG)cells_[i].c, mon_.rc.bottom - H_ + (LONG)(base_ - icon_ * (1 + logic::kAmp) - 6 * s_) };
}
void DockView::Hold(int ms) { hold_ = GetTickCount64() + ms; SetTimer(input_, T_HOLD, ms + 20, nullptr); }
void DockView::SetMenuOpen(bool on) {
    menu_ = on;
    if (on) { SetLabel(-1); ClosePanel(); }
    else {
        POINT p{};
        if (!GetCursorPos(&p) || WindowFromPoint(p) != input_) { tracking_ = false; SetHover(false); }
    }
}

void DockView::Bounce(const wstring& key) {
    if (!look_.animate) return;
    for (auto& c : cells_) if (c.id == key && c.hop) {
        auto a = g_gfx.comp.CreateScalarKeyFrameAnimation();
        auto up = g_gfx.comp.CreateCubicBezierEasingFunction({ .2f, .7f }, { .4f, 1.f });
        auto dn = g_gfx.comp.CreateCubicBezierEasingFunction({ .6f, 0.f }, { .8f, .3f });
        float h[] = { .46f, .30f, .13f };                 // 一次比一次低
        float t = 0, dt[] = { .23f, .17f, .10f };
        a.InsertKeyFrame(0, 0);
        for (int i = 0; i < 3; i++) {
            a.InsertKeyFrame(t += dt[i], -icon_ * h[i], up);
            a.InsertKeyFrame(std::min(1.f, t += dt[i]), 0, dn);
        }
        a.Duration(Ms(1150));
        c.hop.StartAnimation(L"Offset.Y", a);
    }
}

LRESULT CALLBACK DockView::InputProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    auto* v = (DockView*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (v && v->input_) return v->OnInput(m, w, l);
    return DefWindowProcW(h, m, w, l);
}

LRESULT DockView::OnInput(UINT m, WPARAM w, LPARAM l) {
    HWND h = input_;
    auto local = [&](LPARAM lp) {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ClientToScreen(h, &p);
        return POINT{ p.x - mon_.rc.left, p.y - mon_.rc.bottom + H_ };
    };
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        if (!tracking_) {
            POINT real{}; RECT mine{};
            if (!g_test || (GetCursorPos(&real) && GetWindowRect(h, &mine) && PtInRect(&mine, real))) {
                TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, h, 0 };
                tracking_ = TrackMouseEvent(&t);
            }
        }
        if (!visible_) { if (!dwell_) SetTimer(h, T_DWELL, 90, nullptr); dwell_ = true; return 0; }
        POINT q = local(l);
        if (dockorder::Movable(items_, press_) && (w & MK_LBUTTON)) {
            if (!drag_ && std::abs(q.x - pressX_) >= std::max(4.f, 5 * s_)) StartDrag();
            if (drag_) MoveDrag(q);
            return 0; // 按住时不再弹出或切换预览
        }
        if (drag_) { FinishDrag(); return 0; }
        if (InPreview(q)) {   // 经过整个过道时也保持预览，避免斜着移动时误触别的应用
            if (wantPanel_ >= 0) { KillTimer(h, T_PANEL); wantPanel_ = -1; }
            HighlightTile(q);
            return 0;
        }
        if (hotTile_ >= 0) HighlightTile(q);
        float x = (float)q.x;
        p_.InsertScalar(L"M", x);
        SetHover(true);
        int i = Hit(x);
        if (i != mute_) mute_ = -1;                 // 刚点过的图标先不显示名字，免得挡着弹出的东西
        if (i != panelFor_ || i < 0) {
            bool has = i >= 0 && !items_[i].wins.empty(), open = panelFor_ >= 0;
            if (!has) { ClosePanel(); SetLabel(i == mute_ ? -1 : i); }
            else {
                if (!open) SetLabel(i == mute_ ? -1 : i);
                if (wantPanel_ != i) { wantPanel_ = i; SetTimer(h, T_PANEL, open ? 80 : 175, nullptr); }
            }
        } else { KillTimer(h, T_PANEL); wantPanel_ = -1; }
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        pressedTile_ = nullptr;
        if (!drag_) press_ = -1;
        KillTimer(h, T_DWELL);
        dwell_ = false;
        if (edge_ && !hover_) SetTimer(h, T_LEAVE, 380, nullptr);   // 呼出后没动鼠标就离开，也要收回
        if (!drag_ && !menu_) SetHover(false);
        return 0;
    case WM_MOUSEWHEEL: {
        if (panelFor_ < 0 || pressedTile_ || press_ >= 0) return 0;
        auto page = logic::Preview((int)items_[panelFor_].wins.size(), page_);
        if (page.pages <= 1) return 0;
        wheel_ += GET_WHEEL_DELTA_WPARAM(w);
        int steps = wheel_ / WHEEL_DELTA;
        int tail = wheel_ % WHEEL_DELTA;
        int target = std::clamp(page_ - steps, 0, page.pages - 1);
        if (page_ != target) OpenPanel(panelFor_, target);
        wheel_ = tail;
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (drag_) return 0;
        POINT q = local(l);
        pressedTile_ = nullptr;
        if (InPreview(q)) {
            press_ = -1;
            int t = PanelHit(q, &pressedClose_);
            if (t >= 0) pressedTile_ = tiles_[t].win;
            return 0;
        }
        pressX_ = (float)q.x;
        press_ = Hit(pressX_);
        if (press_ >= 0) {
            SetHover(true);
            ClosePanel();
            SetLabel(-1);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT q = local(l);
        if (drag_) {
            MoveDrag(q);
            p_.InsertScalar(L"M", (float)q.x);
            FinishDrag(dropIndex_);
            return 0;
        }
        bool cl = false;
        if (int t = PanelHit(q, &cl); t >= 0 && q.y < panelRc_.bottom) {
            HWND w2 = tiles_[t].win;
            press_ = -1;
            bool sameTile = pressedTile_ == w2 && pressedClose_ == cl;
            pressedTile_ = nullptr;
            DWORD pid = 0;
            if (!sameTile || !GetWindowThreadProcessId(w2, &pid) || pid != tiles_[t].pid) return 0;
            if (cl) { ev_->OnPick(w2, true); return 0; }
            // 先收起预览并交给系统切换。逐个注销实时缩略图放在本次消息的最后。
            vector<Tile> retiring;
            retiring.swap(tiles_);
            ClosePanel(false);
            g_gfx.Commit();
            ev_->OnPick(w2, false);
            PlaceInput();
            for (auto& tile : retiring) Gfx::Free(tile.thumb);
            return 0;
        }
        pressedTile_ = nullptr;
        int p = press_, i = Hit((float)q.x);
        press_ = -1;
        if (p >= 0 && p == i && !InPreview(q)) { ClosePanel(); mute_ = i; SetLabel(-1); ev_->OnClick(i, GetKeyState(VK_SHIFT) < 0, Above(i)); }
        return 0;
    }
    case WM_CANCELMODE:
        FinishDrag();
        pressedTile_ = nullptr;
        press_ = -1;
        break;
    case WM_CAPTURECHANGED:
        if ((HWND)l != h) FinishDrag();
        return 0;
    case WM_KEYDOWN:
        if (drag_ && w == VK_ESCAPE) { FinishDrag(); return 0; }
        break;
    case WM_MBUTTONUP: {
        if (drag_) return 0;
        auto p = local(l);
        int i = InPreview(p) ? -1 : Hit((float)p.x);
        if (i >= 0) ev_->OnClick(i, true, Above(i));
        return 0;
    }
    case WM_RBUTTONUP: {
        if (drag_) { FinishDrag(); return 0; }
        auto p = local(l);
        float x = (float)p.x;
        int i = InPreview(p) ? panelFor_ : Hit(x);
        POINT pt{ mon_.rc.left + (LONG)(i >= 0 ? cells_[i].c : x), mon_.rc.bottom - H_ + (LONG)(base_ - icon_ * (1 + logic::kAmp) - 4 * s_) };
        ev_->OnMenu(i, pt, mon_.handle);
        return 0;
    }
    case WM_TIMER:
        if (w == T_DRAG) {
            // Dock 不抢键盘焦点。仅拖动期间检查取消或在别处松开的情况。
            int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
            if (drag_ && (GetAsyncKeyState(VK_ESCAPE) < 0 || GetAsyncKeyState(button) >= 0)) FinishDrag();
            return 0;
        }
        KillTimer(h, w);
        if (w == T_DWELL) {
            POINT p; RECT r;
            GetCursorPos(&p); GetWindowRect(h, &r);
            dwell_ = false;
            if (g_test || PtInRect(&r, p)) {
                edge_ = true;
                p_.InsertScalar(L"M", (float)(p.x - mon_.rc.left));
            }
        }
        if (w == T_PANEL) { if (hover_ && wantPanel_ >= 0) OpenPanel(wantPanel_); return 0; }
        if (w == T_HOLD && !visible_) glass_.Drop();
        if (w == T_LEAVE && !hover_) edge_ = false;
        Evaluate(AppWindows());
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
