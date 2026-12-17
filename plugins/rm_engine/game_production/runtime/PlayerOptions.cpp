#include "rm_engine/game_production/runtime/PlayerOptions.h"

#include "platform/Shell.h"

namespace rm::game_production {

PlayerOptions PlayerOptions::FromJson(const json::Value& doc) {
    PlayerOptions o;
    if (!doc.IsObject() || doc.Get("kind").AsString() != kPlayerOptionsKind) return o;
    for (const auto& m : doc.Members()) {
        if (m.first == "kind" || m.first == "format") continue;
        o.doc_.Set(m.first, m.second);
    }
    return o;
}

json::Value PlayerOptions::ToJson() const {
    json::Value out = json::Value::MakeObject();
    out.Set("kind", kPlayerOptionsKind);
    out.Set("format", kPlayerOptionsFormat);
    for (const auto& m : doc_.Members()) out.Set(m.first, m.second);
    return out;
}

void PlayerOptions::SetGroup(std::string_view group, json::Value saved) {
    json::Value* had = doc_.Find(group);
    if (!had || !had->IsObject()) {
        doc_.Set(group, std::move(saved));
        return;
    }
    for (auto& m : saved.Members()) had->Set(m.first, std::move(m.second));  // (知らないキーはそのまま)
}

PlayerOptions ReadPlayerOptions(const std::filesystem::path& saveFolder) {
    if (saveFolder.empty()) return {};
    const std::filesystem::path file = saveFolder / kPlayerOptionsFileName;
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return {};
    std::string err;
    const auto bytes = platform::ReadFileBytes(file, &err);
    if (!bytes) return {};
    const auto doc = json::Parse(*bytes);
    return doc ? PlayerOptions::FromJson(*doc) : PlayerOptions{};
}

bool WritePlayerOptions(const std::filesystem::path& saveFolder, const PlayerOptions& options, std::string* why) {
    if (saveFolder.empty()) return true;
    std::error_code ec;
    std::filesystem::create_directories(saveFolder, ec);
    return platform::WriteFileAtomic(saveFolder / kPlayerOptionsFileName, json::Write(options.ToJson()), why);
}

}  // namespace rm::game_production
