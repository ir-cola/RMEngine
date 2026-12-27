#include "rm_engine/game_x_navigation/editor/Connector.h"

#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/assets/AssetViews.h"
#include "editor/lang/Lang.h"
#include "editor/help/HelpPage.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/GameExport.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_navigation/editor/NavLines.h"
#include "rm_engine/game_x_navigation/editor/NavTab.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/navigation/runtime/NavFile.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <format>
#include <optional>
#include <string>

namespace rm::game_x_navigation {

namespace {

using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using game_production::Scene;

// --- 部品の欄のドロップダウン: エージェントの型 / エリアの種類 (シーンの設定「ナビ」から) ---------------------
bool FieldIs(const reflect::TypeDesc& type, const reflect::FieldPath& path, std::string_view name) {
    return path.size() == 1 && path[0] < type.fields.size() && std::string_view(type.fields[path[0]].name) == name;
}

std::vector<editor::inspector::Choice> AreaChoices(const Scene& scene) {
    std::vector<editor::inspector::Choice> out;
    if (const NavSettings* s = scene.Setting<NavSettings>()) {
        for (const NavAreaKind& a : s->areas) out.push_back({std::to_string(a.id), Utf8ToWide(TrU8(a.name))});
    }
    return out;
}

std::vector<editor::inspector::Choice> TypeChoices(const Scene& scene) {
    std::vector<editor::inspector::Choice> out;
    if (const NavSettings* s = scene.Setting<NavSettings>()) {
        for (const NavAgentType& t : s->agentTypes) out.push_back({std::to_string(t.id), Utf8ToWide(TrU8(t.name))});
    }
    return out;
}

std::optional<std::vector<editor::inspector::Choice>> VolumeChoices(editor::SoftwareHost&, const Scene& scene, int, const reflect::FieldPath& path) {
    if (!FieldIs(reflect::TypeOf<NavMeshVolume>(), path, "agentType")) return std::nullopt;
    return TypeChoices(scene);
}
std::optional<std::vector<editor::inspector::Choice>> Volume2DChoices(editor::SoftwareHost&, const Scene& scene, int, const reflect::FieldPath& path) {
    if (!FieldIs(reflect::TypeOf<NavMeshVolume2D>(), path, "agentType")) return std::nullopt;
    return TypeChoices(scene);
}
std::optional<std::vector<editor::inspector::Choice>> SideChoices(editor::SoftwareHost&, const Scene& scene, int, const reflect::FieldPath& path) {
    if (!FieldIs(reflect::TypeOf<NavSideVolume>(), path, "agentType")) return std::nullopt;
    return TypeChoices(scene);
}
std::optional<std::vector<editor::inspector::Choice>> AgentChoices(editor::SoftwareHost& host, const Scene& scene, int entity, const reflect::FieldPath& path) {
    if (!FieldIs(reflect::TypeOf<NavAgent>(), path, "agentType")) return std::nullopt;
    (void)host, (void)entity;
    return TypeChoices(scene);
}
std::optional<std::vector<editor::inspector::Choice>> GeometryChoices(editor::SoftwareHost&, const Scene& scene, int, const reflect::FieldPath& path) {
    if (!FieldIs(reflect::TypeOf<NavGeometry>(), path, "area")) return std::nullopt;
    return AreaChoices(scene);
}
std::optional<std::vector<editor::inspector::Choice>> AreaFieldChoices(editor::SoftwareHost&, const Scene& scene, int, const reflect::FieldPath& path) {
    if (!FieldIs(reflect::TypeOf<NavArea>(), path, "area")) return std::nullopt;
    return AreaChoices(scene);
}
std::optional<std::vector<editor::inspector::Choice>> LinkChoices(editor::SoftwareHost&, const Scene& scene, int, const reflect::FieldPath& path) {
    if (!FieldIs(reflect::TypeOf<NavLink>(), path, "area")) return std::nullopt;
    return AreaChoices(scene);
}

// --- ナビの動く者と体の形を持つ部品 (物理のキャラクター: 口 body) の値が違うときの印と「合わせる」(憲法 2: 値は型だけが持つ) ---
struct BodyMismatch {
    const NavBodyInfo* info = nullptr;
    NavBody body;
    const NavAgentType* type = nullptr;
};
std::optional<BodyMismatch> MismatchOf(editor::SoftwareHost& host, const Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<NavAgent>().name) : nullptr;
    const NavSettings* s = scene.Setting<NavSettings>();
    if (!c || !c->Known() || !s) return std::nullopt;
    const NavAgentType* type = FindAgentType(*s, static_cast<const NavAgent*>(c->value.Get())->agentType);
    if (!type) return std::nullopt;
    for (const auto& b : host.Registry().Contributions<NavBodyInfo>(kNavBodyPoint)) {
        NavBody body;
        if (!b.item->bodyOf || !b.item->bodyOf(scene, entity, body)) continue;
        auto differ = [](float x, float y) { return std::fabs(x - y) > 0.005f; };
        if (differ(body.radius, type->radius) || differ(body.height, type->height) || differ(body.maxSlope, type->maxSlope) ||
            differ(body.stepHeight, type->stepHeight)) {
            return BodyMismatch{b.item, body, type};
        }
    }
    return std::nullopt;
}
std::wstring AgentNote(editor::SoftwareHost& host, const Scene& scene, int entity) {
    const auto m = MismatchOf(host, scene, entity);
    if (!m) return {};
    return TrF(L"⚠ {}と体の形が違います (半径 {:.2f} / 型 {:.2f}・高さ {:.2f} / {:.2f}・坂 {:.0f} / {:.0f}・段差 {:.2f} / {:.2f})", Utf8ToWide(TrU8(m->info->name)),
               m->body.radius, m->type->radius, m->body.height, m->type->height, m->body.maxSlope, m->type->maxSlope, m->body.stepHeight, m->type->stepHeight);
}
std::vector<editor::w::Action> AgentFixes(const game_production::ComponentFixHost& fh, const Scene& scene, int entity) {
    std::vector<editor::w::Action> out;
    if (!fh.host) return out;
    const auto m = MismatchOf(*fh.host, scene, entity);
    if (!m) return out;
    editor::w::Action a;
    const std::string bodyName = TrU8(m->info->name);
    a.label = TrF(L"型「{}」を{}に合わせる", Utf8ToWide(TrU8(m->type->name)), Utf8ToWide(bodyName));
    const int typeId = m->type->id;
    const NavBody body = m->body;
    auto edit = fh.edit;
    a.run = [edit, typeId, body, name = m->type->name] {
        edit(std::format("型「{}」をキャラクターに合わせる", name), [typeId, body](Scene& s) {
            NavSettings* st = s.Setting<NavSettings>();
            if (!st) return;
            for (NavAgentType& t : st->agentTypes) {
                if (t.id != typeId) continue;
                t.radius = body.radius, t.height = body.height, t.maxSlope = body.maxSlope, t.stepHeight = body.stepHeight;
            }
        });
    };
    out.push_back(std::move(a));
    return out;
}
std::wstring AgentFixLabel() { return editor::Tr(L"直す"); }

// --- 書き出し: .rmnav を確かめて Baked/<id>.rmnav に (知らないチャンク・エディターだけの物は入れない) ----------------
game_production::BakeResult BakeNav(const game_production::ExportAsset& a, game_production::ExportBaked& out, std::string* error) {
    if (asset::Extension(PathToUtf8(a.file.filename())) != ".rmnav") return game_production::BakeResult::NotMine;
    std::string why;
    const auto bytes = platform::ReadFileBytes(a.file, &why);
    if (!bytes) {
        if (error) *error = why;
        return game_production::BakeResult::Failed;
    }
    navigation::NavFileHead head;
    const auto data = navigation::ReadNavFile(*bytes, &head, &why);
    if (!data) {
        if (error) *error = why;
        return game_production::BakeResult::Failed;
    }
    out.path = "Baked/" + a.id + ".rmnav";
    out.files.push_back({out.path, navigation::WriteNavFile(*data, head)});
    out.note = std::format("ナビメッシュを入れました: {} (区画 {}・型「{}」・焼いた版 {})", a.rel, data->tiles.size(), head.agentName, head.engine);
    return game_production::BakeResult::Done;
}
bool NeedsNav(const game_production::ExportAsset&) { return true; }

// アセットのプレビュー: 焼いた時の値と大きさ (形そのものはシーンビューと「ナビ」のタブで見る)。
std::unique_ptr<editor::AssetViewPart> OpenNav(const editor::AssetViewRequest& request) {
    return editor::MakeOutlineView(request, [](const editor::AssetViewRequest& r, std::string* error) -> std::shared_ptr<std::vector<editor::OutlineRow>> {
        const auto bytes = editor::ReadViewBytes(r, 512u << 20, nullptr, error);
        if (!bytes) return nullptr;
        navigation::NavFileHead head;
        const auto data = navigation::ReadNavFile(*bytes, &head, error);
        if (!data) return nullptr;
        auto rows = std::make_shared<std::vector<editor::OutlineRow>>();
        const auto add = [&](std::wstring name, std::wstring value) { rows->push_back({0, std::move(name), std::move(value), false}); };
        add(editor::Tr(L"型"), Utf8ToWide(head.agentName));
        add(editor::Tr(L"体の半径と高さ"), std::format(L"{:.2f} m · {:.2f} m", data->agent.radius, data->agent.height));
        add(editor::Tr(L"登れる坂と段差"), std::format(L"{:.0f}° · {:.2f} m", data->agent.maxSlope, data->agent.maxClimb));
        add(editor::Tr(L"歩ける区画の数"), std::format(L"{} / {}", data->tiles.size(), data->tilesX * data->tilesZ));
        add(editor::Tr(L"区画の一辺"), std::format(L"{:.2f} m", data->tileSize));
        add(editor::Tr(L"つなぎの線の数"), std::format(L"{}", data->links.size()));
        add(editor::Tr(L"焼いたエンジンの版"), Utf8ToWide(head.engine));
        return rows;
    });
}

// 書き出す前に: 焼いていない・古いナビメッシュを知らせる (止めない: docs/NAVIGATION.md 7 章)。
void CheckNav(editor::SoftwareHost& host, const Scene& scene, std::vector<std::string>& warnings) {
    const NavSettings* settings = scene.Setting<NavSettings>();
    if (!settings) return;
    const Worlds worlds = WorldsOf(scene);
    std::vector<const NavSourceInfo*> sources;
    for (const auto& s : host.Registry().Contributions<NavSourceInfo>(kNavSourcePoint)) sources.push_back(s.item);
    game_production::AssetAccess assets;
    assets.file = [&host](const AssetRef& ref) { return host.AssetFile(ref); };
    for (const NavVolume& v : Volumes(scene, worlds)) {
        if (!v.active) continue;
        if (v.volume.baked.Empty()) {
            if (!v.volume.runtimeBake) warnings.push_back(std::format("ナビメッシュ「{}」はまだ焼いていません (「ナビ」タブの「焼く」)", v.name));
            continue;
        }
        const auto file = host.AssetFile(v.volume.baked);
        std::string why;
        const auto bytes = file.empty() ? std::nullopt : platform::ReadFileBytes(file, &why);
        navigation::NavFileHead head;
        if (!bytes || !navigation::ReadNavFile(*bytes, &head, &why)) {
            warnings.push_back(std::format("ナビメッシュ「{}」の焼いた物がありません", v.name));
            continue;
        }
        const NavAgentType* type = FindAgentType(*settings, v.volume.agentType);
        if (type && !v.volume.runtimeBake &&
            navigation::FingerprintText(Fingerprint(scene, worlds, v, *type, sources, &assets)) != head.fingerprint) {
            warnings.push_back(std::format("ナビメッシュ「{}」が古いままです (「ナビ」タブで焼き直してください)", v.name));
        }
    }
}

}  // namespace

int MakeVolume(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビメッシュ"), parent, index);
    game_production::AddComponentTo<space3d::Transform>(scene, id);
    game_production::AddComponentTo<NavMeshVolume>(scene, id);
    return id;
}

int MakeAgent(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビの動く者"), parent, index);
    game_production::AddComponentTo<space3d::Transform>(scene, id);
    game_production::AddComponentTo<NavAgent>(scene, id);
    return id;
}

int MakeArea(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビのエリア"), parent, index);
    game_production::AddComponentTo<space3d::Transform>(scene, id);
    game_production::AddComponentTo<NavArea>(scene, id);
    return id;
}

int MakeVolume2D(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビメッシュ 2D"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    game_production::AddComponentTo<NavMeshVolume2D>(scene, id);
    return id;
}

int MakeArea2D(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビのエリア"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    if (NavArea* a = game_production::AddComponentTo<NavArea>(scene, id)) a->size = {4, 4, 4};
    return id;
}

int MakeWall2D(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビの壁"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    if (NavArea* a = game_production::AddComponentTo<NavArea>(scene, id)) {
        a->shape = NavAreaShape::Polygon;
        a->points = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        a->wall = true;
    }
    return id;
}

int MakeAgent2D(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビの動く者"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    game_production::AddComponentTo<NavAgent>(scene, id);
    return id;
}

int MakeGridAgent(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("マス目の動く者"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    game_production::AddComponentTo<NavGridAgent>(scene, id);
    return id;
}

int MakeSideVolume(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("横から見るナビ"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    game_production::AddComponentTo<NavSideVolume>(scene, id);
    return id;
}

int MakeSideAgent(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("横の動く者"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    game_production::AddComponentTo<NavSideAgent>(scene, id);
    return id;
}

int MakeLadder(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("はしご"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    game_production::AddComponentTo<NavLadder>(scene, id);
    return id;
}

int MakeLink2D(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("つなぎの線"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    if (NavLink* l = game_production::AddComponentTo<NavLink>(scene, id)) l->end = {3, 0, 0};
    return id;
}

int MakeObstacle2D(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビの障害物"), parent, index);
    game_production::AddComponentTo<space2d::Transform2D>(scene, id);
    game_production::AddComponentTo<NavObstacle>(scene, id);
    return id;
}

int MakeLink(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("つなぎの線"), parent, index);
    game_production::AddComponentTo<space3d::Transform>(scene, id);
    game_production::AddComponentTo<NavLink>(scene, id);
    return id;
}

int MakeObstacle(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("ナビの障害物"), parent, index);
    game_production::AddComponentTo<space3d::Transform>(scene, id);
    game_production::AddComponentTo<NavObstacle>(scene, id);
    return id;
}

void RegisterEditor(editor::PluginRegistry& registry) {
    // 「ナビ」タブ: 焼く・古い印・経路を試す・型とエリア (NavTab.h)。
    // 「自動で焼き直す」はタブを閉じていても (background)。
    static const game_production::ViewPanelInfo kTab{"navigation", TrKey(L"ナビ"), &CreateNavTab, true};
    registry.Contribute(game_production::kViewPanelPoint, kTab);
    // シーンビューの線: 範囲の箱・焼いたナビメッシュの縁・エリアの形 (焼いたファイルを読むので hostLines)。
    static const game_production::SceneLinesInfo kLines{.hostLines = &NavSceneLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    // 階層の 追加 ▸ ナビ。
    static const game_production::CreateItemInfo kItems[] = {
        {.label = TrKey(L"ナビメッシュ"), .folder = TrKey(L"ナビ"), .make = &MakeVolume},
        {.label = TrKey(L"ナビのエリア"), .folder = TrKey(L"ナビ"), .make = &MakeArea},
        {.label = TrKey(L"ナビの動く者"), .folder = TrKey(L"ナビ"), .make = &MakeAgent},
        {.label = TrKey(L"つなぎの線"), .folder = TrKey(L"ナビ"), .make = &MakeLink},
        {.label = TrKey(L"ナビの障害物"), .folder = TrKey(L"ナビ"), .make = &MakeObstacle},
    };
    for (const auto& item : kItems) registry.Contribute(game_production::kCreateItemPoint, item);
    // 部品の欄の型・エリアをドロップダウンで。
    static const game_production::ComponentLook kVolumeLook{.type = &reflect::TypeOf<NavMeshVolume>, .choices = &VolumeChoices};
    registry.Contribute(game_production::kComponentLookPoint, kVolumeLook);
    static const game_production::ComponentLook kGeometryLook{.type = &reflect::TypeOf<NavGeometry>, .choices = &GeometryChoices};
    registry.Contribute(game_production::kComponentLookPoint, kGeometryLook);
    static const game_production::ComponentLook kAgentLook{
        .type = &reflect::TypeOf<NavAgent>, .choices = &AgentChoices, .note = &AgentNote, .fixes = &AgentFixes, .fixLabel = &AgentFixLabel,
        .help = editor::HelpPage("rm_engine/game_x_navigation")};
    registry.Contribute(game_production::kComponentLookPoint, kAgentLook);
    static const game_production::ComponentLook kAreaLook{.type = &reflect::TypeOf<NavArea>, .choices = &AreaFieldChoices};
    registry.Contribute(game_production::kComponentLookPoint, kAreaLook);
    static const game_production::ComponentLook kLinkLook{.type = &reflect::TypeOf<NavLink>, .choices = &LinkChoices};
    registry.Contribute(game_production::kComponentLookPoint, kLinkLook);
    static const game_production::ComponentLook kVolume2DLook{.type = &reflect::TypeOf<NavMeshVolume2D>, .choices = &Volume2DChoices};
    registry.Contribute(game_production::kComponentLookPoint, kVolume2DLook);
    static const game_production::ComponentLook kSideLook{.type = &reflect::TypeOf<NavSideVolume>, .choices = &SideChoices};
    registry.Contribute(game_production::kComponentLookPoint, kSideLook);
    // 書き出し: 焼いたナビメッシュ (.rmnav)。
    static const game_production::ExportBaker kBaker{&BakeNav, &NeedsNav};
    registry.Contribute(game_production::kExportBakePoint, kBaker);
    static const game_production::ExportCheck kCheck{&CheckNav};
    registry.Contribute(game_production::kExportCheckPoint, kCheck);
    static const editor::AssetViewer kView{.extensions = ".rmnav", .open = &OpenNav};
    registry.Contribute(editor::kAssetViewPoint, kView);
}

}  // namespace rm::game_x_navigation
