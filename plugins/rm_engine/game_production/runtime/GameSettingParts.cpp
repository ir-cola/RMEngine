#include "rm_engine/game_production/runtime/GameSettingParts.h"

#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <algorithm>

namespace rm::game_production {

std::vector<const reflect::TypeDesc*> GameSettingTypes(const RuntimeRegistry& registry) {
    std::vector<const reflect::TypeDesc*> out;
    for (const auto& s : registry.Contributions<GameSettingInfo>(kGameSettingPoint)) {
        const reflect::TypeDesc* t = &s.item->type();
        if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    }
    return out;
}

void GameSettingParts::SetTypes(std::vector<const reflect::TypeDesc*> types) {
    types_ = std::move(types);
    std::vector<Component> was = std::move(parts_);
    parts_.clear();
    for (const Component& c : was) {
        if (Find(c.type)) continue;
        parts_.push_back(Scene::ReadComponent(Scene::SaveComponent(c), types_, true, nullptr));
    }
    AddMissing();
}

void GameSettingParts::Load(const json::Value& list, reflect::Warnings* warnings) {
    parts_.clear();
    for (const auto& item : list.Items()) {
        if (!item.IsObject() || item.Get("type").AsString().empty() || Find(item.Get("type").AsString())) continue;
        parts_.push_back(Scene::ReadComponent(item, types_, true, warnings));
    }
    AddMissing();
}

json::Value GameSettingParts::Save() const {
    if (parts_.empty()) return json::Value();
    json::Value list = json::Value::MakeArray();
    for (const Component& c : parts_) list.Push(Scene::SaveComponent(c));
    return list;
}

Component* GameSettingParts::Find(std::string_view type) {
    for (Component& c : parts_) {
        if (c.type == type) return &c;
    }
    return nullptr;
}

const Component* GameSettingParts::Find(std::string_view type) const { return const_cast<GameSettingParts*>(this)->Find(type); }

bool GameSettingParts::AllDefault() const {
    for (const Component& c : parts_) {
        if (!c.Known() || !c.unknowns.Empty()) return false;
        const reflect::Object byDefault(*c.value.Type());
        if (!reflect::Equals(*c.value.Type(), c.value.Get(), byDefault.Get())) return false;
    }
    return true;
}

void GameSettingParts::AddMissing() {
    for (const reflect::TypeDesc* t : types_) {
        if (Find(t->name)) continue;
        Component c;
        c.type = t->name;
        c.value = reflect::Object(*t);
        parts_.push_back(std::move(c));
    }
}

void PluginsWithChangedGameSettings(const GameSettingParts& parts, const std::vector<Contributed<GameSettingInfo>>& offered, std::vector<PluginId>& out) {
    for (const auto& o : offered) {
        const reflect::TypeDesc& t = o.item->type();
        const Component* c = parts.Find(t.name);
        if (!c || !c->Known() || std::find(out.begin(), out.end(), o.plugin) != out.end()) continue;
        const reflect::Object byDefault(t);
        if (!reflect::Equals(t, c->value.Get(), byDefault.Get())) out.push_back(o.plugin);
    }
}

// --- GameSettings.h ------------------------------------------------------------------------------

int LayerNumber(const std::vector<std::string>& names, std::string_view layer) {
    if (layer.empty()) return 0;
    const auto it = std::find(names.begin(), names.end(), layer);
    return it != names.end() ? static_cast<int>(it - names.begin()) + 1 : -1;
}

json::Value SaveGameSettings(const GameSettings& settings, const reflect::Unknowns* unknowns) {
    json::Value o = reflect::Save(settings, unknowns);
    if (json::Value parts = settings.parts.Save(); parts.IsNull()) {
        o.Erase("parts");
    } else {
        o.Set("parts", std::move(parts));
    }
    return o;
}

void LoadGameSettings(GameSettings& settings, const json::Value& v, reflect::Unknowns* unknowns, reflect::Warnings* warnings) {
    reflect::Load(settings, v, unknowns, warnings);
    if (unknowns) {  // ("parts" は欄ではないので知らないキーに入る: 二重に持たない)
        auto& keys = unknowns->keys;
        keys.erase(std::remove_if(keys.begin(), keys.end(), [](const json::Value::Member& m) { return m.first == "parts"; }), keys.end());
    }
    settings.parts.Load(v.Get("parts"), warnings);
}

}  // namespace rm::game_production
