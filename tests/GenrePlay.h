// ジャンルの見本 (plugins/rm_engine/genre_*/templates/...) のテストが一緒に使う道具: テンプレートの本物のシーンと
// Prefab を、テンプレートのスクリプト (Scripts.dll なし) で Play のように動かす。入力はテンプレートの設定のもの。
#pragma once

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "core/asset/AssetIndex.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Prefab.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rmtest {

inline std::string ReadAllBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// テンプレートの入っているフォルダ (plugins/rm_engine/<plugin>/templates/<name>)。
inline std::filesystem::path GenreFolder(std::string_view plugin, std::string_view name) {
    return RepoRoot() / "plugins" / "rm_engine" / std::filesystem::path(plugin) / "templates" / std::filesystem::path(name);
}

struct GenrePlay {
    using Register = void (*)(rm::RuntimeRegistry&);
    using EditScene = std::function<void(rm::json::Value&)>;
    using EditPrefab = std::function<void(const std::string& file, rm::json::Value&)>;

    rm::RuntimeRegistry registry;
    rm::game_production::ScriptModule module;
    rm::game_production::ScriptWorld world;
    RmApi api{};
    rm::game_production::Scene scene;
    rm::game_production::ScriptRunner runner;
    std::vector<rm::game_production::InputAction> actions;
    rm::game_production::InputFrame input;
    std::vector<std::string> logs;
    std::map<std::string, rm::json::Value> prefabs;  // guid -> Prefab のファイル
    float step = 1.0f / 30.0f;
    std::function<void(float)> afterFrame;  // スクリプトの後に毎フレーム (物理を進めるなど。空: 何もしない)

    // folder: テンプレート。scene: Assets/Scenes のファイル名。plugins: 登録するランタイム (つなぎ・ジャンル)。
    // types: シーンの部品の型 (テンプレートのスクリプトの型は足す)。edit / editPrefab: 読んだ JSON を変える (試しやすく)。
    GenrePlay(const std::filesystem::path& folder, const char* sceneFile, const std::vector<std::pair<rm::PluginId, Register>>& plugins,
              std::vector<const rm::reflect::TypeDesc*> types, const EditScene& edit = {}, const EditPrefab& editPrefab = {}) {
        namespace fs = std::filesystem;
        using namespace rm;
        using namespace rm::game_production;
        for (const auto& [id, reg] : plugins) {
            registry.BeginPlugin(id);
            reg(registry);
            registry.EndPlugin();
        }
        const auto tpl = json::Parse(ReadAllBytes(folder / "template.json"));
        CHECK(tpl.has_value());
        GameSettings settings;
        reflect::Warnings warnings;
        if (tpl) reflect::Load(settings, tpl->Get("project").Get("softwareData").Items()[0].Get("data").Get("settings"), nullptr, &warnings);
        actions = settings.input;
        std::error_code ec;
        for (fs::directory_iterator f(folder / "Assets" / "Prefabs", ec), end; !ec && f != end; f.increment(ec)) {
            if (f->path().extension() != L".meta") continue;
            const auto id = asset::GuidInMeta(ReadAllBytes(f->path()));
            auto doc = json::Parse(ReadAllBytes(fs::path(f->path()).replace_extension()));
            CHECK(id.has_value() && doc.has_value());
            if (!id || !doc) continue;
            if (editPrefab) editPrefab(fs::path(f->path()).replace_extension().filename().string(), *doc);
            prefabs[*id] = std::move(*doc);
        }
        world.parts = ScriptApiParts(registry);
        world.registry = &registry;
        world.actions = &actions;
        world.screen = {1920, 1080};
        world.readInput = [this] { return input; };
        world.log = [this](int, std::string_view text) { logs.emplace_back(text); };
        world.prefab = [this](const AssetRef& r) -> const json::Value* {
            auto it = prefabs.find(r.guid);
            return it == prefabs.end() ? nullptr : &it->second;
        };
        api = MakeScriptApi(world);
        CHECK(module.SetBuiltins(BuiltinScriptsOf(registry), api).empty());
        for (const reflect::TypeDesc* t : module.Types()) types.push_back(t);
        scene.SetComponentTypes(types);
        std::string err;
        auto doc = ReadSceneFile(ReadAllBytes(folder / "Assets" / "Scenes" / sceneFile), &err);
        CHECK(doc.has_value());
        if (doc) {
            if (edit) edit(*doc);
            scene.Load(*doc, &warnings);
        }
        CHECK(warnings.empty());
        world.scene = &scene;
    }
    GenrePlay(const GenrePlay&) = delete;

    void Frames(int n) {
        for (int i = 0; i < n; ++i) {
            runner.Frame(scene, world, module, {}, step);
            if (afterFrame) afterFrame(step);
        }
    }
    void Seconds(float s) { Frames(static_cast<int>(s / step + 0.5f)); }
    // キーを 1 フレーム押して離す (離した後も 1 フレーム進める)。
    void Tap(int vk) {
        input.keys[static_cast<size_t>(vk)] = 1;
        Frames(1);
        input.keys[static_cast<size_t>(vk)] = 0;
        Frames(1);
    }
    bool Logged(std::string_view part) const {
        return std::any_of(logs.begin(), logs.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
    }
    int Tagged(std::string_view tag) const {
        int n = 0;
        for (const auto& e : scene.Entities()) n += e.data.tag == tag ? 1 : 0;
        return n;
    }
    int Named(std::string_view name) const {
        int n = 0;
        for (const auto& e : scene.Entities()) n += e.data.name == name ? 1 : 0;
        return n;
    }
    int Find(std::string_view name) const {
        for (const auto& e : scene.Entities()) {
            if (e.data.name == name) return e.data.id;
        }
        return 0;
    }
};

// シーン / Prefab の JSON の、型 type の部品の欄 key を v に変える。
inline void EditScript(rm::json::Value& doc, std::string_view type, const char* key, const rm::json::Value& v) {
    for (rm::json::Value& e : doc.Find("entities")->Items()) {
        for (rm::json::Value& c : e.Find("components")->Items()) {
            if (c.Get("type").AsString() == type) c.Find("data")->Set(key, v);
        }
    }
}

}  // namespace rmtest
