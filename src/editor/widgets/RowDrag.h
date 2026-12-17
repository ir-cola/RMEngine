#pragma once
// 行の並びをつまみでドラッグして並べ替えるときの計算 (純粋。RMTests でテストする)。インスペクターの配列の要素と、
// アニメーションのタブのルールの行が使う (同じ式を 2 か所に書かない)。落とす所の線は w::DrawInsertLine。

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace rm::editor::w {

// 落とす所: 行 `slot` の前 (行の数 = 末尾)。`tops`: 行の上端 (上から)、`rowH`: 行の高さ (その半分を越えたら次へ)。
inline size_t DropSlot(std::span<const float> tops, float rowH, float y) {
    size_t slot = 0;
    while (slot < tops.size() && y > tops[slot] + rowH * 0.5f) ++slot;
    return slot;
}

// `from` 番目を `slot` (DropSlot) へ落としたときの新しい番号。動かない (自分の前か後ろ): nullopt。
inline std::optional<size_t> MovedTo(size_t from, size_t slot) {
    if (slot == from || slot == from + 1) return std::nullopt;
    return slot > from ? slot - 1 : slot;
}

// `list` の `from` 番目を `slot` へ動かす。動いたら true。
template <class T>
bool MoveToSlot(std::vector<T>& list, size_t from, size_t slot) {
    if (from >= list.size() || slot > list.size()) return false;
    const std::optional<size_t> to = MovedTo(from, slot);
    if (!to) return false;
    T moved = std::move(list[from]);
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(from));
    list.insert(list.begin() + static_cast<std::ptrdiff_t>(*to), std::move(moved));
    return true;
}

}  // namespace rm::editor::w
