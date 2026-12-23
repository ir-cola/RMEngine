// プロジェクトのテンプレート (editor/project/Templates) のテスト: template.json を読む、木、
// ノードに必要なインストール、新しいプロジェクトの .rmpf と Layout.json、"ソフトで絞る" の
// グループ - と、plugins/ に入っているテンプレート (読める、最初のシーンが警告なしで読める)。

#include "Test.h"

#include "editor/project/Project.h"
#include "editor/project/Templates.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/easy_controls_x_3d/runtime/Id.h"
#include "rm_engine/easy_controls_x_3d/runtime/Register.h"
#include "rm_engine/easy_controls_x_2d/runtime/Id.h"
#include "rm_engine/easy_controls_x_2d/runtime/Register.h"
#include "rm_engine/genre_stg/runtime/Id.h"
#include "rm_engine/genre_stg/runtime/Register.h"
#include "rm_engine/genre_action3d/runtime/Id.h"
#include "rm_engine/genre_action3d/runtime/Register.h"
#include "rm_engine/genre_race/runtime/Id.h"
#include "rm_engine/genre_race/runtime/Register.h"
#include "rm_engine/genre_rpg/runtime/Id.h"
#include "rm_engine/genre_rpg/runtime/Register.h"
#include "rm_engine/genre_action/runtime/Id.h"
#include "rm_engine/genre_action/runtime/Register.h"
#include "rm_engine/genre_puzzle/runtime/Id.h"
#include "rm_engine/genre_puzzle/runtime/Register.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "core/asset/AssetIndex.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Figure2D.h"
#include "rm_engine/game_x_2d/runtime/Spin2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_dialog/runtime/DialogBox.h"
#include "rm_engine/game_production/runtime/WorldSave.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui_x_3d/runtime/WorldUi.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Light.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/Spin.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/paths/runtime/Id.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/Register.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/timeline/runtime/Director.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"
#include "rm_engine/tween/runtime/Motion.h"
#include "rm_engine/decals/runtime/Decal.h"
#include "rm_engine/decals_x_physics/runtime/Id.h"
#include "rm_engine/decals_x_physics/runtime/Register.h"
#include "rm_engine/game_x_mesh_edit/runtime/Id.h"
#include "rm_engine/game_x_mesh_edit/runtime/Register.h"
#include "rm_engine/pixel_art_x_2d/runtime/Id.h"
#include "rm_engine/pixel_art_x_2d/runtime/Register.h"
#include "rm_engine/game_x_mesh_edit/runtime/Sliceable.h"
#include "rm_engine/vehicles/runtime/Id.h"
#include "rm_engine/vehicles/runtime/Register.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles_x_audio/runtime/BicycleSound.h"
#include "rm_engine/vehicles_x_audio/runtime/EngineSound.h"
#include "rm_engine/game_x_particles/runtime/ParticleSystem.h"
#include "rm_engine/animation_x_physics/runtime/Ragdoll.h"
#include "rm_engine/game_x_animation/runtime/Animator.h"
#include "rm_engine/game_ai/runtime/Components.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>

using namespace rm;
using namespace rm::editor;

namespace {

PluginId Id(const char* name) { return {"rm_engine", name}; }

PluginManifest Manifest(const char* name, std::vector<PluginId> requirements = {}) {
    PluginManifest m;
    m.id = Id(name);
    m.displayName = name;
    m.requirements = std::move(requirements);
    return m;
}

// game_production にはコネクターが要る。3D 用と 2D 用に 1 つずつ。誰も要らないテーマパック。
std::vector<PluginManifest> World() {
    PluginManifest game = Manifest("game_production");
    game.needsConnector = true;
    PluginManifest x3d = Manifest("game_x_3d", {Id("game_production"), Id("space3d")});
    x3d.connectorFor = Id("game_production");
    PluginManifest x2d = Manifest("game_x_2d", {Id("game_production"), Id("space2d")});
    x2d.connectorFor = Id("game_production");
    return {game, Manifest("space3d"), Manifest("space2d"), x3d, x2d, Manifest("theme_colors")};
}

json::Value Parse(const char* text) {
    auto v = json::Parse(text);
    CHECK(v.has_value());
    return v ? std::move(*v) : json::Value();
}

ProjectTemplate Make(const char* owner, const char* id, std::vector<std::string> path, std::vector<PluginId> plugins = {}, int order = 0) {
    ProjectTemplate t;
    t.plugin = Id(owner);
    t.id = id;
    t.path = std::move(path);
    t.name = id;
    t.order = order;
    t.plugins.push_back(Id(owner));
    for (auto& p : plugins) t.plugins.push_back(p);
    return t;
}

// 白紙 / ゲーム (game) / 3D (game_3d) / STG (stg、3D の下) / 2D (game_2d)
std::vector<ProjectTemplate> GameTemplates() {
    return {BlankTemplate(),
            Make("game_production", "game", {"game"}),
            Make("game_x_2d", "game_2d", {"game", "2d"}, {Id("game_production"), Id("space2d")}, 1),
            Make("game_x_3d", "game_3d", {"game", "3d"}, {Id("game_production"), Id("space3d")}, 0),
            Make("stg_kit", "stg", {"game", "3d", "stg"}, {Id("game_x_3d")})};
}

bool Has(const std::vector<PluginId>& list, const char* name) { return std::find(list.begin(), list.end(), Id(name)) != list.end(); }

}  // namespace

RM_TEST(Template_Parse) {
    const json::Value ok = Parse(R"({
        "kind": "rm_engine.template", "format": 1, "id": "game_3d", "path": ["game", "3d"],
        "name": "3D のゲーム", "description": "説明", "order": 2,
        "plugins": [ {"author": "rm_engine", "name": "space3d"}, {"author": "rm_engine", "name": "game_x_3d"} ],
        "open": {"author": "rm_engine", "plugin": "game_production", "software": "game"},
        "project": {"softwareData": []}, "userSettings": {"softwares": []},
        "future": {"of": "a newer engine"} })");
    std::string err;
    auto t = ParseTemplate(ok, Id("game_x_3d"), &err);
    CHECK(t.has_value());
    if (t) {
        CHECK(t->id == "game_3d" && t->name == "3D のゲーム" && t->description == "説明" && t->order == 2);
        CHECK((t->path == std::vector<std::string>{"game", "3d"}));
        // そのプラグイン自身が先、次にほか。それぞれ 1 回ずつ。
        CHECK((t->plugins == std::vector<PluginId>{Id("game_x_3d"), Id("space3d")}));
        CHECK(t->open.Get("software").AsString() == "game");
        CHECK(t->project.IsObject() && t->userSettings.IsObject());
    }
    // 必要なのは kind / format / id / path / name だけ。
    const json::Value small = Parse(R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["a"], "name": "A"})");
    auto s = ParseTemplate(small, Id("game_production"), &err);
    CHECK(s.has_value() && s->open.IsNull() && s->project.IsNull() && s->plugins.size() == 1);

    for (const char* bad : {
             R"({"kind": "other", "format": 1, "id": "a", "path": ["a"], "name": "A"})",
             R"({"kind": "rm_engine.template", "format": 2, "id": "a", "path": ["a"], "name": "A"})",       // 新しい
             R"({"kind": "rm_engine.template", "format": 1, "id": "A b", "path": ["a"], "name": "A"})",     // id
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": [], "name": "A"})",          // path
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["3D"], "name": "A"})",      // 部分
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["game", "_x"], "name": "A"})",
             R"({"kind": "rm_engine.template", "format": 1, "id": "a__b", "path": ["a"], "name": "A"})",
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": "a", "name": "A"})",
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["a"]})",                    // name
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["a"], "name": "A", "plugins": [{"author": "rm_engine"}]})",
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["a"], "name": "A", "open": {"plugin": "x"}})",
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["a"], "name": "A", "project": []})",
             R"({"kind": "rm_engine.template", "format": 1, "id": "a", "path": ["a"], "name": "A", "userSettings": {"softwares": [{}]}})",
         }) {
        err.clear();
        CHECK(!ParseTemplate(Parse(bad), Id("game_production"), &err) && !err.empty());
    }
}

RM_TEST(TemplateTree_OrderAndBranches) {
    std::vector<ProjectTemplate> list = GameTemplates();
    list.push_back(Make("music_daw", "daw", {"music", "daw"}, {}, 5));  // "music" 自身のテンプレートはない
    const TemplateTree tree = BuildTemplateTree(std::move(list));
    CHECK(tree.warnings.empty());
    std::vector<std::string> labels;
    for (size_t i = 0; i < tree.nodes.size(); ++i) labels.push_back(tree.Label(i));
    // 親が子より先。兄弟は order 順 (白紙が先)。3D の枝は、その下にあるものと一緒に 2D より先。
    CHECK((labels == std::vector<std::string>{"白紙", "game", "game_3d", "stg", "game_2d", "music", "daw"}));
    const size_t game = tree.Find({"game"}), x3d = tree.Find({"game", "3d"}), stg = tree.Find({"game", "3d", "stg"});
    CHECK(tree.nodes[stg].parent == x3d && tree.nodes[x3d].parent == game && tree.nodes[game].parent == static_cast<size_t>(-1));
    CHECK(tree.nodes[stg].depth == 2);
    const size_t music = tree.Find({"music"});
    CHECK(music != static_cast<size_t>(-1) && tree.At(music) == nullptr);  // 枝だけ: その id を表示する
    CHECK(tree.Find({"nothing"}) == static_cast<size_t>(-1));
}

RM_TEST(TemplateTree_TwoAtOnePlace) {
    std::vector<ProjectTemplate> list = GameTemplates();
    list.push_back(Make("other_game", "game_3d_too", {"game", "3d"}));  // 同じ場所: 最初のものが残る
    list.push_back(Make("game_x_3d", "game_3d", {"game", "3d_again"}));  // 同じプラグイン、同じ id
    const TemplateTree tree = BuildTemplateTree(std::move(list));
    CHECK(tree.warnings.size() == 2);
    CHECK(tree.At(tree.Find({"game", "3d"}))->plugin == Id("game_x_3d"));
    CHECK(tree.Find({"game", "3d_again"}) == static_cast<size_t>(-1));
}

RM_TEST(TemplateTree_PluginsOfANode) {
    const TemplateTree tree = BuildTemplateTree(GameTemplates());
    // そのテンプレートと、その下のすべて (設計 09-29: "ゲーム" は 3D と 2D の両方を持ってくる)。
    const auto game = TemplatePlugins(tree, tree.Find({"game"}));
    for (const char* n : {"game_production", "game_x_3d", "space3d", "stg_kit", "game_x_2d", "space2d"}) CHECK(Has(game, n));
    CHECK(game.size() == 6 && game.front() == Id("game_production"));
    // 途中の枝: その下だけ (2D は含まない)。
    const auto x3d = TemplatePlugins(tree, tree.Find({"game", "3d"}));
    CHECK(Has(x3d, "stg_kit") && Has(x3d, "space3d") && !Has(x3d, "space2d") && !Has(x3d, "game_x_2d"));
    const auto x2d = TemplatePlugins(tree, tree.Find({"game", "2d"}));
    CHECK(x2d.size() == 3 && !Has(x2d, "space3d"));
    CHECK(TemplatePlugins(tree, tree.Find({"blank"})).empty());
    CHECK(TemplatePlugins(tree, 999).empty());
}

RM_TEST(TemplateTree_InstallPlan) {
    const auto world = World();
    // 何も入っていない: 2D のゲームにはゲーム制作、2D 空間、そのコネクターが要る (3D は要らない)。
    std::vector<PluginId> unavailable;
    const auto all2d = TemplateInstallPlan({Id("game_x_2d"), Id("game_production"), Id("space2d")}, world, {}, &unavailable);
    CHECK(unavailable.empty());
    CHECK(Has(all2d, "game_production") && Has(all2d, "space2d") && Has(all2d, "game_x_2d"));
    CHECK(!Has(all2d, "space3d") && !Has(all2d, "game_x_3d"));  // このエンジンの最初のコネクターではない
    // ゲーム制作だけ: 最初のコネクター (とその空間) を持ってくる。インストールしたときと同じ。
    const auto alone = TemplateInstallPlan({Id("game_production")}, world, {}, nullptr);
    CHECK(Has(alone, "game_x_3d") && Has(alone, "space3d"));
    // 必要なものを、それを要るものより先に。それぞれ 1 回ずつ。
    auto at = [&](const std::vector<PluginId>& v, const char* n) { return std::find(v.begin(), v.end(), Id(n)) - v.begin(); };
    CHECK(at(all2d, "space2d") < at(all2d, "game_x_2d") && at(all2d, "game_production") < at(all2d, "game_x_2d"));
    for (const PluginId& id : all2d) CHECK(std::count(all2d.begin(), all2d.end(), id) == 1);
    // 3D 側が入っている: 2D のゲームは 2D 側だけを持ってくる。
    const std::vector<PluginId> ready{Id("game_production"), Id("space3d"), Id("game_x_3d")};
    const auto more = TemplateInstallPlan({Id("game_x_2d"), Id("game_production"), Id("space2d")}, world, ready, nullptr);
    CHECK((more == std::vector<PluginId>{Id("space2d"), Id("game_x_2d")}));
    // 全部ある: コピーするものはない。
    std::vector<PluginId> everything;
    for (const auto& m : world) everything.push_back(m.id);
    CHECK(TemplateInstallPlan({Id("game_x_2d"), Id("game_production")}, world, everything, nullptr).empty());
    // このエンジンにないプラグイン。
    TemplateInstallPlan({Id("stg_kit"), Id("space3d")}, world, {}, &unavailable);
    CHECK((unavailable == std::vector<PluginId>{Id("stg_kit")}));
}

RM_TEST(Template_NewProjectFile) {
    json::Value doc = json::Value::MakeObject();
    doc.Set("kind", kProjectKind);
    doc.Set("name", "MyGame");
    doc.Set("plugins", json::Value::MakeArray());
    ProjectTemplate t = Make("game_x_3d", "game_3d", {"game", "3d"});
    t.project = Parse(R"({
        "name": "not this", "plugins": [{"author": "x", "name": "y"}], "kind": "nope",
        "softwareData": [ {"author": "rm_engine", "plugin": "game_production", "software": "game", "data": {"scene": {}}},
                          {"author": "rm_engine", "plugin": "game_production", "software": "other", "data": {}} ],
        "extra": 5 })");
    ApplyTemplate(doc, t);
    // 核のキーは核のもの。
    CHECK(doc.Get("name").AsString() == "MyGame" && doc.Get("kind").AsString() == kProjectKind);
    CHECK(doc.Get("template").Get("author").AsString() == "rm_engine" && doc.Get("template").Get("plugin").AsString() == "game_x_3d" &&
          doc.Get("template").Get("id").AsString() == "game_3d");
    CHECK(doc.Get("extra").AsInt() == 5 && doc.Get("softwareData").Items().size() == 2);
    // データがあるプラグインは (1 回だけ) 記録する。保存するときと同じ。
    const auto used = ParsePluginIdList(doc.Get("plugins"), nullptr);
    CHECK(used && (*used == std::vector<PluginId>{Id("game_production")}));

    // 白紙: 記録だけ。
    json::Value blank = json::Value::MakeObject();
    blank.Set("plugins", json::Value::MakeArray());
    ApplyTemplate(blank, BlankTemplate());
    CHECK(blank.Get("template").Get("id").AsString() == "blank" && !blank.Get("template").Find("author"));
    CHECK(blank.Get("plugins").Items().empty() && !blank.Find("softwareData"));
}

RM_TEST(Template_FirstLayout) {
    CHECK(TemplateLayout(BlankTemplate()).IsNull());
    ProjectTemplate t = Make("game_x_3d", "game_3d", {"game", "3d"});
    t.open = Parse(R"({"author": "rm_engine", "plugin": "game_production", "software": "game"})");
    t.userSettings = Parse(R"({"softwares": [
        {"author": "rm_engine", "plugin": "game_production", "software": "game", "view": {"a": 1}},
        {"author": "rm_engine", "plugin": "game_production", "software": "game", "view": {"a": 2}} ]})");
    const json::Value l = TemplateLayout(t);
    CHECK(l.Get("kind").AsString() == kLayoutKind && l.Get("formatVersion").AsInt() == kLayoutFormatVersion);
    CHECK(l.Get("active").Get("software").AsString() == "game" && l.Get("active").Get("plugin").AsString() == "game_production");
    // ソフトごとに 1 件 (最初のもの)。
    CHECK(l.Get("softwares").Items().size() == 1 && l.Get("softwares").Items()[0].Get("view").Get("a").AsInt() == 1);
    // 開くソフトだけ。
    t.userSettings = {};
    const json::Value o = TemplateLayout(t);
    CHECK(o.Get("active").IsObject() && !o.Find("softwares"));
}

RM_TEST(Template_SoftwareGroups) {
    auto world = World();
    PluginManifest paint = Manifest("paint_brushes");
    paint.softwares = {"illust"};  // どのテンプレートも要らない: どのソフトのものかを示す
    world.push_back(paint);
    PluginManifest ui = Manifest("game_ui_kit", {Id("game_production")});
    ui.softwares = {"game"};
    world.push_back(ui);
    std::vector<ProjectTemplate> list{BlankTemplate(), Make("game_production", "game", {"game"}),
                                      Make("game_x_3d", "game_3d", {"game", "3d"}, {Id("space3d")}),
                                      Make("game_x_2d", "game_2d", {"game", "2d"}, {Id("space2d")})};
    const auto groups = GroupPluginsBySoftware(BuildTemplateTree(std::move(list)), world);
    CHECK(groups.size() == 2);  // 白紙は何も要らない: ソフトではない
    CHECK(groups[0].id == "game" && groups[0].name == "game");
    for (const char* n : {"game_production", "space3d", "space2d", "game_x_3d", "game_x_2d", "game_ui_kit"}) CHECK(Has(groups[0].plugins, n));
    CHECK(!Has(groups[0].plugins, "theme_colors") && !Has(groups[0].plugins, "paint_brushes"));
    CHECK(groups[1].id == "illust" && groups[1].name == "illust" && (groups[1].plugins == std::vector<PluginId>{Id("paint_brushes")}));

    // どのテンプレートも要らないコネクター: つながるものすべてのソフトに入る (コネクターのコネクター
    // も、その前に並べる)。2 つのソフトのプラグインをつなぐもの: どちらにも入らない。
    PluginManifest sparks = Manifest("sparks");
    sparks.softwares = {"game"};
    PluginManifest sparksX = Manifest("sparks_x_physics", {Id("game_x_sparks"), Id("game_production"), Id("sparks")});
    sparksX.connectorFor = Id("game_x_sparks");
    PluginManifest gameX = Manifest("game_x_sparks", {Id("game_production"), Id("sparks")});
    gameX.connectorFor = Id("game_production");
    PluginManifest mixed = Manifest("paint_x_sparks", {Id("paint_brushes"), Id("sparks")});
    mixed.connectorFor = Id("paint_brushes");
    for (PluginManifest m : {sparks, sparksX, gameX, mixed}) world.push_back(std::move(m));
    std::vector<ProjectTemplate> again{BlankTemplate(), Make("game_production", "game", {"game"})};
    const auto joined = GroupPluginsBySoftware(BuildTemplateTree(std::move(again)), world);
    CHECK(joined.size() == 2 && joined[0].id == "game");
    for (const char* n : {"sparks", "game_x_sparks", "sparks_x_physics"}) CHECK(Has(joined[0].plugins, n));
    CHECK(!Has(joined[0].plugins, "paint_x_sparks") && !Has(joined[1].plugins, "paint_x_sparks"));

    // plugin.json の "software": id の配列。
    std::string err;
    auto m = ParsePluginManifest(Parse(R"({"author": "rm_engine", "name": "paint_brushes", "software": ["illust", "game"]})"), &err);
    CHECK(m && (m->softwares == std::vector<std::string>{"illust", "game"}));
    CHECK(!ParsePluginManifest(Parse(R"({"author": "rm_engine", "name": "paint_brushes", "software": "illust"})"), &err));
    CHECK(!ParsePluginManifest(Parse(R"({"author": "rm_engine", "name": "paint_brushes", "software": [1]})"), &err));
}

// このリポジトリのテンプレート: 読める、所定の場所にある、最初のデータがそのまま読める。
RM_TEST(Template_ThePlugins) {
    namespace fs = std::filesystem;
    const fs::path plugins = rmtest::RepoRoot() / "plugins";
    std::vector<ProjectTemplate> list{BlankTemplate()};
    std::error_code ec;
    for (fs::recursive_directory_iterator it(plugins, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().filename() != "template.json" || it->path().parent_path().parent_path().filename() != "templates") continue;
        const fs::path pluginDir = it->path().parent_path().parent_path().parent_path();
        const PluginId owner{pluginDir.parent_path().filename().string(), pluginDir.filename().string()};
        std::ifstream in(it->path(), std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const auto doc = json::Parse(text);
        CHECK(doc.has_value());
        if (!doc) continue;
        std::string err;
        auto t = ParseTemplate(*doc, owner, &err);
        CHECK(t.has_value());
        if (!t) continue;
        // 名指しされるプラグインは、このリポジトリにある。
        for (const PluginId& id : t->plugins) CHECK(fs::exists(plugins / id.author / id.name / "plugin.json"));
        t->folder = it->path().parent_path();
        list.push_back(std::move(*t));
    }
    const TemplateTree tree = BuildTemplateTree(std::move(list));
    CHECK(tree.warnings.empty());
    CHECK(tree.templates.size() == 39);  // 2D の簡易操作・会話・3D の世界の UI・デバッグコンソール・乗り物・2D のパーティクル・ラグドール・デカール・斬るの見本・イラスト・小さな星 (3D・2D)・ジャンルの見本 (STG・パズル・横アクション・RPG・レース・3D アクション)・アクセシビリティ・ドット絵の見本・実績・AI の見本・タイムラインの見本・エフェクトの見本を足した
    // タイルマップの見本はタイルマップ・物理を持ってくる (つなぎも一緒に)。
    const auto tiles = TemplatePlugins(tree, tree.Find({"game", "2d", "tilemap"}));
    CHECK(Has(tiles, "tilemap") && Has(tiles, "physics") && Has(tiles, "space2d") && !Has(tiles, "space3d"));
    for (const auto& path : std::vector<std::vector<std::string>>{{"blank"}, {"game"}, {"game", "3d"}, {"game", "3d", "physics"}, {"game", "3d", "joints"}, {"game", "3d", "easy_controls"}, {"game", "3d", "tween"}, {"game", "3d", "timeline"}, {"game", "3d", "effects"}, {"game", "3d", "path"}, {"game", "3d", "vehicles"}, {"game", "3d", "ragdoll"}, {"game", "3d", "decals"}, {"game", "3d", "slice"}, {"game", "3d", "navigation"}, {"game", "3d", "terrain"}, {"game", "3d", "world_ui"}, {"game", "2d"}, {"game", "2d", "scenes"}, {"game", "2d", "ui"}, {"game", "2d", "dialog"}, {"game", "2d", "console"}, {"game", "2d", "navigation"}, {"game", "2d", "easy_controls"}, {"game", "2d", "particles"}, {"game", "2d", "achievements"}, {"game", "2d", "accessibility"}, {"game", "2d", "stg"}, {"game", "2d", "puzzle"}, {"game", "2d", "action"}, {"game", "2d", "rpg"}, {"game", "3d", "race"}, {"game", "3d", "action"}, {"illust"}}) {
        CHECK(tree.At(tree.Find(path)) != nullptr);
    }
    // ゲーム を選ぶと、両方の空間と両方のコネクターが付いてくる。
    const auto game = TemplatePlugins(tree, tree.Find({"game"}));
    for (const char* n : {"game_production", "space3d", "space2d", "game_x_3d", "game_x_2d", "game_ui"}) CHECK(Has(game, n));
    // UI サンプルはゲーム UI (とそれを作る 2D 空間) を持ってくる。3D は持ってこない。
    const auto ui = TemplatePlugins(tree, tree.Find({"game", "2d", "ui"}));
    CHECK(Has(ui, "game_ui") && Has(ui, "space2d") && !Has(ui, "space3d"));
    // 会話の見本は会話と、その前提のゲーム UI を持ってくる。
    const auto talk = TemplatePlugins(tree, tree.Find({"game", "2d", "dialog"}));
    CHECK(Has(talk, "game_dialog") && Has(talk, "game_ui") && Has(talk, "space2d") && !Has(talk, "space3d"));
    // ジャンルの見本 STG は、ジャンル: STG と、使う部品のプラグイン (簡易操作・ゲーム UI・パーティクル) を持ってくる。3D は持ってこない。
    const auto stg = TemplatePlugins(tree, tree.Find({"game", "2d", "stg"}));
    CHECK(Has(stg, "genre_stg") && Has(stg, "easy_controls") && Has(stg, "game_ui") && Has(stg, "particles") && Has(stg, "space2d") && !Has(stg, "space3d"));
    // ジャンルの見本 3D アクションは、ジャンル: 3D アクションと、簡易操作・物理・ゲーム UI を持ってくる。2D は持ってこない。
    const auto action3d = TemplatePlugins(tree, tree.Find({"game", "3d", "action"}));
    CHECK(Has(action3d, "genre_action3d") && Has(action3d, "easy_controls") && Has(action3d, "physics") && Has(action3d, "game_ui") && Has(action3d, "space3d") && !Has(action3d, "space2d"));
    // ジャンルの見本 レースは、ジャンル: レースと、乗り物・物理・ゲーム UI を持ってくる。2D は持ってこない。
    const auto racing = TemplatePlugins(tree, tree.Find({"game", "3d", "race"}));
    CHECK(Has(racing, "genre_race") && Has(racing, "vehicles") && Has(racing, "physics") && Has(racing, "game_ui") && Has(racing, "space3d") && !Has(racing, "space2d"));
    // ジャンルの見本 RPG は、ジャンル: RPG と、物理・ゲーム UI を持ってくる。3D は持ってこない。
    const auto rpg = TemplatePlugins(tree, tree.Find({"game", "2d", "rpg"}));
    CHECK(Has(rpg, "genre_rpg") && Has(rpg, "game_ui") && Has(rpg, "physics") && Has(rpg, "space2d") && !Has(rpg, "space3d"));
    // ジャンルの見本 横アクションは、ジャンル: 横アクションと、簡易操作・物理・Tween (動く床) を持ってくる。3D は持ってこない。
    const auto action = TemplatePlugins(tree, tree.Find({"game", "2d", "action"}));
    CHECK(Has(action, "genre_action") && Has(action, "easy_controls") && Has(action, "physics") && Has(action, "tween") && Has(action, "space2d") && !Has(action, "space3d"));
    // ジャンルの見本 パズルは、ジャンル: パズルとゲーム UI を持ってくる。3D と物理は持ってこない。
    const auto puzzle = TemplatePlugins(tree, tree.Find({"game", "2d", "puzzle"}));
    CHECK(Has(puzzle, "genre_puzzle") && Has(puzzle, "game_ui") && Has(puzzle, "space2d") && !Has(puzzle, "space3d") && !Has(puzzle, "physics"));
    // デバッグコンソールの見本はデバッグコンソールを持ってくる (ゲーム UI はいらない)。
    const auto console = TemplatePlugins(tree, tree.Find({"game", "2d", "console"}));
    CHECK(Has(console, "debug_console") && Has(console, "space2d") && !Has(console, "space3d"));
    // 実績の見本は実績と、その前提のゲーム UI (言語) を持ってくる。
    const auto trophies = TemplatePlugins(tree, tree.Find({"game", "2d", "achievements"}));
    CHECK(Has(trophies, "achievements") && Has(trophies, "game_ui") && Has(trophies, "space2d") && !Has(trophies, "space3d"));
    // ラグドールの見本はつなぎ アニメーション × 物理 と、その前提 (アニメーション・物理・3D) を持ってくる。
    const auto doll = TemplatePlugins(tree, tree.Find({"game", "3d", "ragdoll"}));
    CHECK(Has(doll, "animation_x_physics") && Has(doll, "game_x_animation") && Has(doll, "physics") && Has(doll, "space3d") && !Has(doll, "space2d"));
    // 斬るの見本は形の加工と物理を持ってくる (つなぎ ゲーム制作 × 形の加工 は入れるときに一緒に来る)。
    const auto slice = TemplatePlugins(tree, tree.Find({"game", "3d", "slice"}));
    CHECK(Has(slice, "mesh_edit") && Has(slice, "physics") && Has(slice, "space3d") && !Has(slice, "space2d"));
    // ナビの見本はナビゲーションと、そのつなぎ (ゲーム制作 × ナビゲーション) を持ってくる。
    const auto nav = TemplatePlugins(tree, tree.Find({"game", "3d", "navigation"}));
    CHECK(Has(nav, "navigation") && Has(nav, "game_x_navigation") && Has(nav, "space3d"));
    // AI の見本はゲームの AI と、その前提 (ナビ・道・物理・アニメーション) を持ってくる。
    const auto ai = TemplatePlugins(tree, tree.Find({"game", "3d", "ai"}));
    CHECK(Has(ai, "game_ai") && Has(ai, "navigation") && Has(ai, "game_x_navigation") && Has(ai, "paths") && Has(ai, "physics") && Has(ai, "space3d"));
    // 地形の見本は地形と物理を持ってくる (つなぎ 地形 × 物理 は入れるときに一緒に来る)。
    const auto terrainSample = TemplatePlugins(tree, tree.Find({"game", "3d", "terrain"}));
    CHECK(Has(terrainSample, "terrain") && Has(terrainSample, "physics") && Has(terrainSample, "space3d"));
    // 簡易操作の見本は簡易操作と物理を持ってくる (つなぎ 簡易操作 × 3D は入れるときに一緒に来る)。
    const auto easy = TemplatePlugins(tree, tree.Find({"game", "3d", "easy_controls"}));
    CHECK(Has(easy, "easy_controls") && Has(easy, "physics") && Has(easy, "space3d") && !Has(easy, "space2d"));
    // 2D の見本は 2D の空間だけ (3D のプラグインは入らない: docs/NEXT_DESIGN.md 6-d の 1)。
    const auto easy2d = TemplatePlugins(tree, tree.Find({"game", "2d", "easy_controls"}));
    CHECK(Has(easy2d, "easy_controls") && Has(easy2d, "physics") && Has(easy2d, "space2d") && !Has(easy2d, "space3d"));
    // 物の Tween の見本は Tween と物理を持ってくる (つなぎ Tween × 3D・Tween × 物理 は入れるときに一緒に来る)。
    const auto tweenSample = TemplatePlugins(tree, tree.Find({"game", "3d", "tween"}));
    CHECK(Has(tweenSample, "tween") && Has(tweenSample, "physics") && Has(tweenSample, "space3d") && !Has(tweenSample, "space2d"));
    // 見回りと周回の見本は道と物理を持ってくる (つなぎ 道 × 3D・道 × 物理 は入れるときに一緒に来る)。
    const auto pathSample = TemplatePlugins(tree, tree.Find({"game", "3d", "path"}));
    CHECK(Has(pathSample, "paths") && Has(pathSample, "physics") && Has(pathSample, "space3d") && !Has(pathSample, "space2d"));
    // 地形の見本は地形と、そのつなぎ (ゲーム制作 × 地形。ゲーム制作 × 3D はその前提として入る) を持ってくる。
    const auto ground = TemplatePlugins(tree, tree.Find({"game", "3d", "terrain"}));
    CHECK(Has(ground, "terrain"));
    CHECK(Has(ground, "game_x_terrain"));
    CHECK(!Has(ground, "space2d"));
    // ... と 音 (サンプルのジャンプ音、3D / 2D テンプレートの BGM。そのコネクターも一緒に来る)。
    for (const auto& path : std::vector<std::vector<std::string>>{{"game"}, {"game", "3d"}, {"game", "2d"}}) CHECK(Has(TemplatePlugins(tree, tree.Find(path)), "audio"));

    using namespace rm::game_production;
    // プラグインに一緒にコンパイルしたテンプレートのスクリプト (簡易移動・簡易カメラ): エンジンが持つ型。
    RuntimeRegistry registry;
    registry.BeginPlugin(easy_controls_x_3d::kPluginId.Id());
    easy_controls_x_3d::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(easy_controls_x_2d::kPluginId.Id());
    easy_controls_x_2d::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(rm::path::kPluginId.Id());  // (テンプレートのスクリプト 道のイベントを出す)
    rm::path::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(vehicles::kPluginId.Id());  // (テンプレートのスクリプト 乗り物の操作)
    vehicles::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(game_x_mesh_edit::kPluginId.Id());  // (テンプレートのスクリプト マウスで斬る)
    game_x_mesh_edit::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(decals_x_physics::kPluginId.Id());  // (テンプレートのスクリプト 弾の跡を撃つ)
    decals_x_physics::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(genre_stg::kPluginId.Id());  // (テンプレートのスクリプト STG のゲーム・自機・敵 ...)
    genre_stg::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(genre_action3d::kPluginId.Id());  // (テンプレートのスクリプト 3D アクションのゲーム・敵・ボス・回復)
    genre_action3d::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(genre_race::kPluginId.Id());  // (テンプレートのスクリプト レースのゲーム・レースの車)
    genre_race::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(genre_rpg::kPluginId.Id());  // (テンプレートのスクリプト RPG のゲーム・主人公・町の人)
    genre_rpg::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(genre_action::kPluginId.Id());  // (テンプレートのスクリプト 横アクションのゲーム・敵 ...)
    genre_action::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(genre_puzzle::kPluginId.Id());  // (テンプレートのスクリプト 箱押しの盤)
    genre_puzzle::RegisterRuntime(registry);
    registry.EndPlugin();
    registry.BeginPlugin(pixel_art_x_2d::kPluginId.Id());  // (ゲームの設定の欄 ドットの画面)
    pixel_art_x_2d::RegisterRuntime(registry);
    registry.EndPlugin();
    ScriptWorld scriptWorld;
    const RmApi scriptApi = MakeScriptApi(scriptWorld);
    ScriptModule builtins;
    CHECK(builtins.SetBuiltins(BuiltinScriptsOf(registry), scriptApi).empty());
    for (const ProjectTemplate& t : tree.templates) {
        for (const auto& entry : t.project.Get("softwareData").Items()) {
            CHECK(entry.Get("plugin").AsString() == "game_production" && entry.Get("software").AsString() == "game");
            const json::Value& data = entry.Get("data");
            Scene scene;
            std::vector<const reflect::TypeDesc*> types{&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>(),
                                     &reflect::TypeOf<game_x_3d::Light>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(),
                                     &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>(),
                                     &reflect::TypeOf<game_x_2d::Sprite>(), &reflect::TypeOf<physics::Rigidbody>(),
                                     &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<game_x_audio::AudioSource>(),
                                     &reflect::TypeOf<game_x_2d::Spin2D>(), &reflect::TypeOf<game_ui::UiCanvas>(), &reflect::TypeOf<game_ui::UiRect>(),
                                     &reflect::TypeOf<game_ui::UiText>(), &reflect::TypeOf<game_ui::UiImage>(), &reflect::TypeOf<game_ui::UiButton>(),
                                     &reflect::TypeOf<game_ui::UiBar>(), &reflect::TypeOf<game_ui::UiStyle>(), &reflect::TypeOf<game_ui::UiInputField>(),
                                     &reflect::TypeOf<game_ui::UiToggle>(), &reflect::TypeOf<game_ui::UiSlider>(), &reflect::TypeOf<game_ui::UiScroll>(), &reflect::TypeOf<game_ui::UiScreenKeyboard>(),
                                     &reflect::TypeOf<game_x_navigation::NavMeshVolume>(), &reflect::TypeOf<game_x_navigation::NavAgent>(),
                                     &reflect::TypeOf<game_x_navigation::NavMeshVolume2D>(), &reflect::TypeOf<game_x_navigation::NavArea>(), &reflect::TypeOf<game_x_navigation::NavGeometry>(),
                                     &reflect::TypeOf<game_x_tilemap::TileGrid>(), &reflect::TypeOf<game_x_tilemap::TileLayer>(), &reflect::TypeOf<physics::Character>(),
                                     &reflect::TypeOf<game_x_terrain::TerrainRenderer>()};
            types.push_back(&reflect::TypeOf<tween::Motion>());
            types.push_back(&reflect::TypeOf<rm::path::Path>());
            types.push_back(&reflect::TypeOf<rm::path::PathFollower>());
            types.push_back(&reflect::TypeOf<physics::Joint>());
            types.push_back(&reflect::TypeOf<game_dialog::DialogBox>());
            types.push_back(&reflect::TypeOf<game_x_3d::Spin>());
            types.push_back(&reflect::TypeOf<game_ui_x_3d::UiWorld>());
            types.push_back(&reflect::TypeOf<vehicles::Vehicle>());
            types.push_back(&reflect::TypeOf<vehicles_x_audio::EngineSound>());
            types.push_back(&reflect::TypeOf<vehicles_x_audio::BicycleSound>());
            types.push_back(&reflect::TypeOf<game_x_particles::ParticleSystem>());
            types.push_back(&reflect::TypeOf<game_x_2d::Figure2D>());
            types.push_back(&reflect::TypeOf<game_production::Saveable>());  // (ジャンルの見本 RPG: 世界ごとセーブ)
            types.push_back(&reflect::TypeOf<game_x_animation::Animator>());
            types.push_back(&reflect::TypeOf<game_ai::AiSenses>());
            types.push_back(&reflect::TypeOf<game_ai::AiBrain>());
            types.push_back(&reflect::TypeOf<animation_x_physics::Ragdoll>());
            types.push_back(&reflect::TypeOf<decals::Decal>());
            types.push_back(&reflect::TypeOf<game_x_mesh_edit::Sliceable>());
            types.push_back(&reflect::TypeOf<game_x_mesh_edit::SliceBlade>());
            types.push_back(&reflect::TypeOf<physics::GravityField>());
            types.push_back(&reflect::TypeOf<timeline::Director>());
            types.push_back(&reflect::TypeOf<game_x_effects::EffectSource>());
            for (const reflect::TypeDesc* s : builtins.Types()) types.push_back(s);
            scene.SetComponentTypes(types, {&reflect::TypeOf<tween::Motion>(), &reflect::TypeOf<physics::Joint>()});
            // 新しい形: シーンは自分のファイルに (テンプレートの Assets/ をプロジェクトへコピー)。
            // リストには .meta の id で名前をつける。
            CHECK(!data.Find("scene"));
            SceneList sceneList;
            reflect::Unknowns listUnknowns;
            reflect::Warnings warnings;
            reflect::Load(sceneList, data.Get("sceneList"), &listUnknowns, &warnings);
            CHECK(listUnknowns.Empty() && !sceneList.scenes.empty());
            // リストの各シーンはテンプレートのファイル (.meta の id で見つける)。下で読むものが、
            // プロジェクトが開くときに使うシーン。
            std::map<std::string, fs::path> files;  // id -> シーンファイル
            std::error_code dirEc;
            for (fs::directory_iterator f(t.folder / "Assets" / "Scenes", dirEc), end; !dirEc && f != end; f.increment(dirEc)) {
                if (f->path().extension() != L".meta") continue;
                std::ifstream metaIn(f->path(), std::ios::binary);
                const std::string meta{std::istreambuf_iterator<char>(metaIn), std::istreambuf_iterator<char>()};
                if (const auto id = asset::GuidInMeta(meta)) files[*id] = fs::path(f->path()).replace_extension();
            }
            for (const AssetRef& ref : sceneList.scenes) CHECK(files.contains(ref.guid));
            CHECK(sceneList.first.Empty() || files.contains(sceneList.first.guid));
            if (!files.contains(OpenScene(sceneList).guid)) continue;
            const fs::path sceneFile = files[OpenScene(sceneList).guid];
            std::ifstream sceneIn(sceneFile, std::ios::binary);
            const std::string sceneText{std::istreambuf_iterator<char>(sceneIn), std::istreambuf_iterator<char>()};
            std::string sceneErr;
            const auto sceneJson = ReadSceneFile(sceneText, &sceneErr);
            CHECK(sceneJson.has_value());
            if (!sceneJson) continue;
            scene.Load(*sceneJson, &warnings);
            // (ここで知らない型は、テンプレート自身のスクリプトだけ)
            std::erase_if(warnings, [&](const std::string& w) {
                std::error_code se;
                for (fs::directory_iterator f(t.folder / "Assets" / "Scripts", se), end; !se && f != end; f.increment(se)) {
                    if (f->path().extension() == L".h" && w.find(f->path().stem().string()) != std::string::npos) return true;
                }
                return false;
            });
            CHECK(warnings.empty());
            CHECK(!scene.Empty());
            for (const SceneEntity& e : scene.Entities()) {
                CHECK(e.unknowns.Empty());
                // (テンプレート自身の Assets/Scripts のスクリプトはその DLL の型なので、ここでは知らない)
                for (const Component& c : e.components) CHECK(c.Known() || fs::exists(t.folder / "Assets" / "Scripts" / (c.type + ".h")));
            }
            GameSettings settings;
            reflect::Unknowns unknowns;
            settings.parts.SetTypes(GameSettingTypes(registry));  // (プラグインが足すゲームの設定の欄も)
            LoadGameSettings(settings, data.Get("settings"), &unknowns, &warnings);
            CHECK(warnings.empty() && unknowns.Empty());
            for (const Component& c : settings.parts.All()) CHECK(c.Known());
            CHECK(settings.space == "3d" || settings.space == "2d");
            // ゲームはシーンのカメラを通して見る。
            const SceneEntity* cam = scene.Find(static_cast<int>(settings.startCamera.id));
            CHECK(cam && (cam->FindComponent(reflect::TypeOf<game_x_3d::Camera>().name) || cam->FindComponent(reflect::TypeOf<game_x_2d::Camera2D>().name)));
        }
        if (!t.project.IsNull()) CHECK(t.open.Get("plugin").AsString() == "game_production");
    }
}
