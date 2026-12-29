#pragma once
#include "common.h"

namespace surface {
inline bool Intersects(RECT a, RECT b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}
inline POINT Center(RECT r) { return { (r.left + r.right) / 2, (r.top + r.bottom) / 2 }; }
inline Config::Loose Position(wstring path, POINT p, int width, int height) {
    return { std::move(path), std::clamp(MulDiv(p.x, 10000, width), 0, 10000),
        std::clamp(MulDiv(p.y, 10000, height), 0, 10000) };
}
// 先占用原位置，再给新图标找最近的空位。任何自动避让都不回写卡片或系统图标。
class Grid {
    RECT area_;
    int w_, h_;
    vector<RECT> blocked_, cells_;
    vector<bool> taken_;
    vector<RECT> freePlaced_;
    bool Clear(RECT r) const {
        for (auto b : blocked_) if (Intersects(b, r)) return false;
        return true;
    }
public:
    Grid(RECT area, int w, int h, int gap, const vector<RECT>& blocked)
        : area_(area), w_(w), h_(h), blocked_(blocked) {
        for (LONG x = area.left; x + w <= area.right; x += w + gap)
            for (LONG y = area.top; y + h <= area.bottom; y += h + gap) {
                RECT r{ x, y, x + w, y + h };
                if (Clear(r)) cells_.push_back(r);
            }
        ClearPage();
    }
    void ClearPage() { taken_.assign(cells_.size(), false); freePlaced_.clear(); }
    bool Place(POINT point, bool snap, RECT& out) {
        bool custom = point.x >= 0 && point.y >= 0;
        if (!snap && custom && area_.right - area_.left >= w_ && area_.bottom - area_.top >= h_) {
            LONG x = std::clamp(point.x - w_ / 2, area_.left, area_.right - w_);
            LONG y = std::clamp(point.y - h_ / 2, area_.top, area_.bottom - h_);
            RECT r{ x, y, x + w_, y + h_ };
            if (Clear(r) && std::none_of(freePlaced_.begin(), freePlaced_.end(), [&](RECT b) { return Intersects(b, r); })) {
                out = r; freePlaced_.push_back(r);
                for (size_t i = 0; i < cells_.size(); ++i) if (Intersects(r, cells_[i])) taken_[i] = true;
                return true;
            }
        }
        size_t best = cells_.size();
        long long score = LLONG_MAX;
        for (size_t i = 0; i < cells_.size(); ++i) {
            if (taken_[i]) continue;
            if (!custom) { best = i; break; }
            auto c = Center(cells_[i]);
            long long x = c.x - point.x, y = c.y - point.y, cost = x * x + y * y;
            if (cost < score) { score = cost; best = i; if (!score) break; }
        }
        if (best >= cells_.size()) return false;
        taken_[best] = true; out = cells_[best];
        if (!snap) freePlaced_.push_back(out);
        return true;
    }
};
}
