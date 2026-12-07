#include "core/reflect/FieldCommand.h"

#include "core/reflect/Object.h"

#include <algorithm>

namespace rm::reflect {

namespace {

// "key" そのもの、または配列の要素 "key[3]" (その中も)。
bool Covers(std::string_view k, std::string_view key) {
    return k.starts_with(key) && (k.size() == key.size() || k[key.size()] == '[');
}

// 読めなかったのでそのまま残した値 (別の種類の値・知らない enum の名前) が、どこかにあるか。
bool HoldsUnread(const Unknowns& u) {
    if (!u.kept.empty() || !u.enums.empty()) return true;
    return std::any_of(u.children.begin(), u.children.end(), [](const Unknowns::Nested& c) { return HoldsUnread(c.value); });
}

// フィールド `key` (配列の要素・入れ子の構造体の中も) に、読めずに残した値があるか。
bool HoldsUnread(const Unknowns& u, std::string_view key) {
    for (const auto& k : u.kept) {
        if (Covers(k.first, key)) return true;
    }
    for (const auto& e : u.enums) {
        if (Covers(e.first, key)) return true;
    }
    return std::any_of(u.children.begin(), u.children.end(),
                       [&](const Unknowns::Nested& c) { return Covers(c.key, key) && HoldsUnread(c.value); });
}

// `path` のフィールドを持つ構造体の型 (Resolve と同じ道。Resolve が通った path だけに使う)。
const TypeDesc& OwnerType(const TypeDesc& type, const FieldPath& path) {
    const TypeDesc* cur = &type;
    for (size_t depth = 0; depth + 1 < path.size(); ++depth) cur = cur->fields[path[depth]].value.structType;
    return *cur;
}

}  // namespace

SetFieldCommand::SetFieldCommand(const TypeDesc& type, FieldPath path, json::Value before, json::Value after,
                                 std::function<EditTarget()> resolve, std::string label, uint64_t mergeKey)
    : type_(type),
      path_(std::move(path)),
      before_(std::move(before)),
      after_(std::move(after)),
      resolve_(std::move(resolve)),
      label_(std::move(label)),
      mergeKey_(mergeKey) {}

bool SetFieldCommand::CanMergeWith(const ICommand& next) const {
    const auto* n = dynamic_cast<const SetFieldCommand*>(&next);
    if (!n || mergeKey_ == 0 || n->mergeKey_ != mergeKey_ || &n->type_ != &type_ || n->path_ != path_) return false;
    // 同じオブジェクト: 別のものでたまたま同じになったキーでは、決して合流しない。
    const EditTarget a = resolve_ ? resolve_() : EditTarget{};
    const EditTarget b = n->resolve_ ? n->resolve_() : EditTarget{};
    return a.object && a.object == b.object;
}

bool SetFieldCommand::MergeWith(const ICommand& next) {
    if (!CanMergeWith(next)) return false;
    after_ = static_cast<const SetFieldCommand&>(next).after_;  // このエントリーは、新しいほうが終わる所で終わるようになる
    return true;
}

void SetFieldCommand::Apply(const json::Value& v) {
    const EditTarget target = resolve_ ? resolve_() : EditTarget{};
    if (!target.object) return;
    const PathTarget t = Resolve(type_, target.object, target.unknowns, path_);
    if (!t.field) return;
    // 途中の構造体 (window.width の window) に別の種類の値が残してあると、保存はそちらを書く (中の欄の
    // 編集が消える)。中の欄を設定した = その構造体を設定した: 途中の階層の残してあった値も捨てる。
    for (size_t depth = 1; depth < path_.size(); ++depth) {
        const FieldPath outer(path_.begin(), path_.begin() + static_cast<std::ptrdiff_t>(depth));
        const PathTarget o = Resolve(type_, target.object, target.unknowns, outer);
        if (o.field && o.unknowns) o.unknowns->ForgetKept(o.field->name);
    }
    // ユーザーが選んだ値は、残してあった知らない enum の名前を置き換える (ユーザー自身の選択)。
    // `before` が持っているので、Undo すると残してあった名前が戻る。
    if (t.unknowns) {
        t.unknowns->ForgetEnum(t.field->name);
        t.unknowns->ForgetKept(t.field->name);  // (ファイルから残してあった別の種類の値: ユーザーの選択がそれを置き換える)
    }
    LoadField(*t.field, t.owner, v, t.unknowns, nullptr);
    // `v` に読めないもの (ファイルにあった別の種類の値・知らない enum の名前: 多くは Undo の `before`) が
    // あった: それは残して書き戻すが、LoadField はその所の値を変えない (ユーザーが入れた値のまま。
    // 2026-12-07: brightness "bright" を 2 にして Undo すると、ファイルは "bright"・画面は 2 のままだった)。
    // 開き直したときと同じに、既定の値の上に `v` を読み直す (読めない所は既定値で動き、値は残る)。
    if (t.unknowns && HoldsUnread(*t.unknowns, t.field->name)) {
        const Object fresh(OwnerType(type_, path_));
        LoadField(*t.field, t.owner, SaveField(*t.field, fresh.Get(), nullptr), nullptr, nullptr);
        LoadField(*t.field, t.owner, v, t.unknowns, nullptr);
    }
}

}  // namespace rm::reflect
