#include "rm_engine/game_production/runtime/PlayerOptions.h"

#include "platform/Shell.h"

#include <format>
#include <utility>

namespace rm::game_production {

std::vector<const PlayerOptionGroup*> PlayerOptionGroups(const RuntimeRegistry& registry) {
    std::vector<const PlayerOptionGroup*> out;
    for (const auto& c : registry.Contributions<PlayerOptionGroup>(kPlayerOptionPoint)) {
        if (!c.item->type || !c.item->name || !*c.item->name) continue;
        bool twice = false;  // (同じ名前の 2 つ目は読まない)
        for (const PlayerOptionGroup* g : out) twice = twice || std::string_view(g->name) == c.item->name;
        if (!twice) out.push_back(c.item);
    }
    return out;
}

PlayerOptions::Group* PlayerOptions::FindGroup(std::string_view name) {
    for (Group& g : groups_) {
        if (name == g.info->name) return &g;
    }
    return nullptr;
}

const PlayerOptions::Group* PlayerOptions::FindGroup(std::string_view name) const {
    for (const Group& g : groups_) {
        if (name == g.info->name) return &g;
    }
    return nullptr;
}

void PlayerOptions::ToDefaults(Group& g) {
    const reflect::TypeDesc& type = g.info->type();
    g.value = reflect::Object(type);
    g.unknowns = {};
    if (g.info->defaults && settings_) {
        if (const void* d = g.info->defaults(*settings_)) type.copy(g.value.Get(), d);
    }
    g.defaults = reflect::Save(type, g.value.Get());
}

void PlayerOptions::Start(std::vector<const PlayerOptionGroup*> groups, const GameSettings* settings) {
    groups_.clear();
    settings_ = settings;
    others_ = json::Value::MakeObject();
    extra_ = json::Value::MakeObject();
    for (const PlayerOptionGroup* info : groups) {
        if (!info || !info->type) continue;
        Group g;
        g.info = info;
        ToDefaults(g);
        groups_.push_back(std::move(g));
    }
    ++version_;
}

bool PlayerOptions::Read(std::string_view text, std::string* why) {
    auto fail = [&](std::string msg) {
        if (why) *why = std::move(msg);
        return false;
    };
    const auto doc = json::Parse(text);
    if (!doc || !doc->IsObject() || doc->Get("kind").AsString() != kPlayerOptionsKind) return fail("options.json が壊れています");
    if (doc->Get("format").AsInt(0) > kPlayerOptionsFormat) return fail("options.json は新しい版のゲームで書かれています");
    for (const auto& [key, value] : doc->Members()) {
        if (key == "kind" || key == "format" || key == "groups") continue;
        extra_.Set(key, value);
    }
    for (const auto& [name, value] : doc->Get("groups").Members()) {
        Group* g = FindGroup(name);
        if (!g) {
            others_.Set(name, value);  // (入っていないプラグインの組: そのまま書き戻す)
            continue;
        }
        if (!value.IsObject()) continue;
        reflect::Load(g->info->type(), g->value.Get(), value, &g->unknowns);  // (書いていない欄は既定のまま)
    }
    ++version_;
    return true;
}

std::string PlayerOptions::Write() const {
    json::Value doc = json::Value::MakeObject();
    doc.Set("kind", kPlayerOptionsKind);
    doc.Set("format", kPlayerOptionsFormat);
    json::Value groups = json::Value::MakeObject();
    for (const Group& g : groups_) {
        const json::Value all = reflect::Save(g.info->type(), g.value.Get(), &g.unknowns);
        json::Value changed = json::Value::MakeObject();
        for (const auto& [key, value] : all.Members()) {
            const json::Value* d = g.defaults.Find(key);
            if (!d || *d != value) changed.Set(key, value);  // (既定と同じ値は書かない)
        }
        if (!changed.Members().empty()) groups.Set(g.info->name, std::move(changed));
    }
    for (const auto& [name, value] : others_.Members()) groups.Set(name, value);
    doc.Set("groups", std::move(groups));
    for (const auto& [key, value] : extra_.Members()) doc.Set(key, value);
    return json::Write(doc);
}

void* PlayerOptions::Find(std::string_view group) {
    Group* g = FindGroup(group);
    return g ? g->value.Get() : nullptr;
}

const void* PlayerOptions::Find(std::string_view group) const {
    const Group* g = FindGroup(group);
    return g ? g->value.Get() : nullptr;
}

const reflect::TypeDesc* PlayerOptions::TypeOf(std::string_view group) const {
    const Group* g = FindGroup(group);
    return g ? g->value.Type() : nullptr;
}

namespace {
const reflect::FieldDesc* FieldNamed(const reflect::TypeDesc& type, std::string_view field) {
    for (const reflect::FieldDesc& f : type.fields) {
        if (!f.transient && field == f.name) return &f;
    }
    return nullptr;
}
}  // namespace

std::optional<json::Value> PlayerOptions::Field(std::string_view group, std::string_view field) const {
    const Group* g = FindGroup(group);
    const reflect::FieldDesc* f = g ? FieldNamed(*g->value.Type(), field) : nullptr;
    if (!f) return std::nullopt;
    return reflect::SaveField(*f, g->value.Get(), &g->unknowns);
}

bool PlayerOptions::SetField(std::string_view group, std::string_view field, const json::Value& v) {
    Group* g = FindGroup(group);
    const reflect::FieldDesc* f = g ? FieldNamed(*g->value.Type(), field) : nullptr;
    if (!f) return false;
    const json::Value before = reflect::SaveField(*f, g->value.Get(), &g->unknowns);
    reflect::Warnings warnings;  // (型の合わない値は読まない: 前のまま)
    reflect::LoadField(*f, g->value.Get(), v, &g->unknowns, &warnings);
    if (reflect::SaveField(*f, g->value.Get(), &g->unknowns) != before) ++version_;
    return true;
}

bool PlayerOptions::Reset(std::string_view group) {
    if (group.empty()) {
        for (Group& g : groups_) ToDefaults(g);
        ++version_;
        return true;
    }
    Group* g = FindGroup(group);
    if (!g) return false;
    ToDefaults(*g);
    ++version_;
    return true;
}

bool LoadPlayerOptions(PlayerOptions& options, const std::filesystem::path& folder, std::string* why) {
    if (folder.empty()) return true;
    const std::filesystem::path file = folder / kPlayerOptionsFileName;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) return true;  // (まだ無い: ゲームの既定)
    const auto bytes = platform::ReadFileBytes(file, why);
    if (!bytes) return false;
    return options.Read(*bytes, why);
}

bool SavePlayerOptions(const PlayerOptions& options, const std::filesystem::path& folder, std::string* why) {
    if (folder.empty()) {
        if (why) *why = "保存する場所がありません";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    return platform::WriteFileAtomic(folder / kPlayerOptionsFileName, options.Write(), why);
}

}  // namespace rm::game_production
