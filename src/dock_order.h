#pragma once
#include "common.h"

// 仅决定 Dock 的显示顺序。固定列表、桌面盒子和日历当天的图案都不参与排序。
namespace dockorder {
inline wstring Key(const Item& it) {
    switch (it.kind) {
    case Item::Start: return L"start";
    case Item::Search: return L"search";
    case Item::Sep: return L"separator";
    case Item::Studio: return L"studio";
    case Item::Tray: return L"tray";
    case Item::Calendar: return L"calendar";
    case Item::Trash: return L"trash";
    default: return L"app:" + it.app.key;
    }
}
inline vector<wstring> Keys(const vector<Item>& items) {
    vector<wstring> result;
    result.reserve(items.size());
    for (auto& i : items) result.push_back(Key(i));
    return result;
}

// 没有自定义顺序时沿用原先的布局。已关闭的应用不占位，新出现的应用放在分隔线前。
inline void Apply(vector<Item>& items, const vector<wstring>& order) {
    if (order.empty()) return;
    std::map<wstring, size_t> rank;
    for (size_t i = 0; i < order.size(); ++i) rank.emplace(order[i], i * 2 + 1);
    auto sep = rank.find(L"separator");
    if (sep == rank.end()) return;
    const size_t added = sep->second - 1;
    vector<std::pair<size_t, size_t>> indices;
    indices.reserve(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        auto it = rank.find(Key(items[i]));
        indices.emplace_back(it == rank.end() ? added : it->second, i);
    }
    if (std::is_sorted(indices.begin(), indices.end())) return;
    std::sort(indices.begin(), indices.end());
    vector<Item> sorted;
    sorted.reserve(items.size());
    for (auto& p : indices) sorted.push_back(std::move(items[p.second]));
    items.swap(sorted);
}

inline bool Movable(const vector<Item>& items, int i) {
    return i >= 0 && i < (int)items.size() && items[i].kind != Item::Sep;
}
inline vector<wstring> Moved(const vector<Item>& items, int from, int to) {
    if (!Movable(items, from) || to < 0 || to >= (int)items.size() || from == to) return {};
    auto keys = Keys(items);
    auto key = std::move(keys[from]);
    keys.erase(keys.begin() + from);
    keys.insert(keys.begin() + to, std::move(key));
    return keys;
}
} // namespace dockorder
