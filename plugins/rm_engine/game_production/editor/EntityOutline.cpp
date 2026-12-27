#include "rm_engine/game_production/editor/EntityOutline.h"

#include "base/Utf.h"
#include "editor/lang/Lang.h"

#include <unordered_map>
#include <unordered_set>

namespace rm::game_production {

namespace {

// ファイルに名前が無いエンティティ (置いた Prefab で、名前を変えていない物): 上書きの中の名前か、Prefab の名前。
std::wstring NameOf(const json::Value& entity, const std::function<std::wstring(std::string_view)>& assetName) {
    if (const json::Value* n = entity.Find("name"); n && n->IsString() && !n->AsString().empty()) return Utf8ToWide(n->AsString());
    if (const json::Value* p = entity.Find("prefab"); p && p->IsObject()) {
        if (const json::Value* a = p->Find("asset"); a && a->IsString() && assetName) {
            if (std::wstring name = assetName(a->AsString()); !name.empty()) return name;
        }
        return L"Prefab";
    }
    return editor::Tr(L"(名前なし)");
}

}  // namespace

std::vector<editor::OutlineRow> EntityOutline(const json::Value& doc, const std::function<std::wstring(std::string_view)>& labelOf,
                                              const std::function<std::wstring(std::string_view)>& assetName, size_t most) {
    std::vector<editor::OutlineRow> rows;
    const json::Value* entities = doc.Find("entities");
    if (!entities || !entities->IsArray()) return rows;
    const auto number = [](const json::Value& e, const char* key) {
        const json::Value* v = e.Find(key);
        return v && v->IsInt() ? v->AsInt() : int64_t{0};
    };
    std::unordered_set<int64_t> ids;
    for (const json::Value& e : entities->Items()) ids.insert(number(e, "id"));
    std::unordered_map<int64_t, std::vector<const json::Value*>> children;  // (親が無くなっている物は、一番上に)
    for (const json::Value& e : entities->Items()) {
        const int64_t parent = number(e, "parent");
        children[parent != number(e, "id") && ids.contains(parent) ? parent : 0].push_back(&e);
    }
    // 前から順に: スタックに積むときは後ろから。
    struct Next {
        const json::Value* entity;
        int depth;
    };
    std::vector<Next> stack;
    const auto push = [&](int64_t parent, int depth) {
        const auto it = children.find(parent);
        if (it == children.end()) return;
        for (size_t i = it->second.size(); i-- > 0;) stack.push_back({it->second[i], depth});
        children.erase(it);  // (同じ番号が 2 つある壊れたファイルでも、1 回だけ)
    };
    push(0, 0);
    while (!stack.empty()) {
        const Next n = stack.back();
        stack.pop_back();
        if (rows.size() >= most) {
            rows.push_back({0, L"…", editor::Tr(L"長いので、ここまで"), false});
            break;
        }
        std::wstring parts;
        if (const json::Value* components = n.entity->Find("components"); components && components->IsArray()) {
            for (const json::Value& c : components->Items()) {
                const json::Value* type = c.Find("type");
                if (!type || !type->IsString()) continue;
                if (!parts.empty()) parts += L" · ";
                parts += labelOf ? labelOf(type->AsString()) : Utf8ToWide(type->AsString());
            }
        }
        const int64_t id = number(*n.entity, "id");
        rows.push_back({n.depth, NameOf(*n.entity, assetName), std::move(parts), id != 0 && children.contains(id)});
        if (id != 0) push(id, n.depth + 1);
    }
    return rows;
}

}  // namespace rm::game_production
