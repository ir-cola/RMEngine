#include "rm_engine/game_x_terrain/editor/Connector.h"

#include "base/FileName.h"
#include "base/Log.h"
#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/GameExport.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <filesystem>
#include <format>
#include <string>

namespace rm::game_x_terrain {

namespace {

using game_production::AddComponentTo;
using game_production::Scene;

// 新しい地形の中身: 既定の大きさ (8 x 8 区画 = マス 1 m で 512 m 四方・高さ -100〜400 m) に見本の起伏と層 1 つ「土」。
std::string NewTerrainBytes() { return terrain::WriteTerrainFile(terrain::EncodeTerrain(terrain::NewTerrain({}, editor::TrU8("土")))); }

// 部品のエンティティの地形 (無ければ null)。
const TerrainRenderer* TerrainOf(const Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<TerrainRenderer>().name) : nullptr;
    return c && c->Known() ? static_cast<const TerrainRenderer*>(c->value.Get()) : nullptr;
}

// インスペクターの見出しの下: 位置だけが効くこと。
std::wstring TerrainNote(editor::SoftwareHost&, const Scene&, int) {
    return editor::Tr(L"Transform の位置に地形の角を置きます (回転と大きさは使いません)");
}

// 欄が空のとき「新しい地形を作る」: Assets/Terrains/<エンティティの名前>.rmterrain を書き (使われていれば 2、3 …)、欄に入れる
// (欄の変更は Undo の 1 件。作ったファイルは Undo しても残る: Prefab にするのと同じ)。
void CreateTerrain(const game_production::ComponentFixHost& h, int entity, std::string entityName) {
    namespace fs = std::filesystem;
    const fs::path dir = h.host->GetProject().AssetsDir() / L"Terrains";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ValidateFileName(entityName, 48) != FileNameError::None) entityName = editor::TrU8("地形");
    fs::path file;
    for (int n = 1; n < 1000; ++n) {
        file = dir / PathFromUtf8(n == 1 ? entityName + terrain::kTerrainExtension : std::format("{} {}{}", entityName, n, terrain::kTerrainExtension));
        if (!fs::exists(file, ec)) break;
    }
    std::string err;
    if (!platform::WriteFileAtomic(file, NewTerrainBytes(), &err)) {
        log::Error("地形を作れません ({}): {}", PathToUtf8(file), err);
        return;
    }
    const AssetRef ref = h.host->AssetOf(file);
    if (ref.Empty()) {
        log::Warn("地形を作りましたが、アセットとして読めません: {}", PathToUtf8(file));
        return;
    }
    h.edit("新しい地形を作る", [entity, ref](Scene& scene) {
        game_production::SceneEntity* e = scene.Find(entity);
        game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<TerrainRenderer>().name) : nullptr;
        if (c && c->Known()) static_cast<TerrainRenderer*>(c->value.Get())->terrain = ref;
    });
    log::Info("地形を作りました: {}", PathToUtf8(file));
}

std::vector<editor::w::Action> TerrainFixes(const game_production::ComponentFixHost& h, const Scene& scene, int entity) {
    std::vector<editor::w::Action> out;
    const TerrainRenderer* t = TerrainOf(scene, entity);
    const game_production::SceneEntity* e = scene.Find(entity);
    if (!h.host || !t || !e || !t->terrain.Empty()) return out;
    editor::w::Action make;
    make.label = editor::Tr(L"新しい地形を作る");
    make.run = [h, entity, name = e->data.name] { CreateTerrain(h, entity, name); };
    out.push_back(std::move(make));
    return out;
}
std::wstring TerrainFixLabel() { return editor::Tr(L"地形が空です"); }

// 追加 ▸ 3D オブジェクト ▸ 地形: 部品「地形」の付いたエンティティ (Undo の 1 件はゲーム制作が積む)。既定の大きさ
// (512 m 四方) の地形が原点の真ん中に来るように、角を (-256, 0, -256) に置く。地形のファイルはインスペクターで作る。
int MakeTerrain(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(editor::TrU8("地形"), parent, index);
    if (auto* tr = AddComponentTo<space3d::Transform>(scene, id)) tr->position = {-256.f, 0.f, -256.f};
    AddComponentTo<TerrainRenderer>(scene, id);
    return id;
}

// 書き出し: .rmterrain を読んで解き、焼いた形 (TERR・HGHT) で Baked/<id>.rmterrain に。
game_production::BakeResult BakeTerrain(const game_production::ExportAsset& a, game_production::ExportBaked& out, std::string* error) {
    if (asset::Extension(PathToUtf8(a.file.filename())) != terrain::kTerrainExtension) return game_production::BakeResult::NotMine;
    std::string why;
    const auto bytes = platform::ReadFileBytes(a.file, &why);
    const auto data = bytes ? terrain::ReadTerrain(*bytes, &why) : std::nullopt;
    if (!data) {
        if (error) *error = std::format("地形 {} を読めません: {}", a.rel, why);
        return game_production::BakeResult::Failed;
    }
    out.path = "Baked/" + a.id + terrain::kTerrainExtension;
    out.files.push_back({out.path, terrain::WriteBakedTerrain(*data)});
    out.note = std::format("地形を焼きました: {} ({} x {} 区画)", a.rel, data->size.chunksX, data->size.chunksZ);
    return game_production::BakeResult::Done;
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    using editor::TrKey;
    // (部品の型と描き手はランタイム側のもの: runtime/Register.cpp。ここはエディターでの見せ方と作り方。)
    static const game_production::ComponentLook kLook{
        .type = &reflect::TypeOf<TerrainRenderer>, .icon = "square", .note = &TerrainNote, .fixes = &TerrainFixes, .fixLabel = &TerrainFixLabel};
    registry.Contribute(game_production::kComponentLookPoint, kLook);
    static const game_production::CreateItemInfo kItem{.label = TrKey(L"地形"), .folder = TrKey(L"3D オブジェクト"), .make = &MakeTerrain};
    registry.Contribute(game_production::kCreateItemPoint, kItem);
    // アセットのパネルの「作成 ▸ 地形」とインスペクター (層のマテリアル。大きさと高さの範囲は見せるだけ)。
    static const editor::AssetFileType kFile{
        .extension = terrain::kTerrainExtension,
        .kind = terrain::kTerrainKind,
        .type = &reflect::TypeOf<terrain::TerrainFile>,
        .label = TrKey(L"地形"),
        .newName = TrKey(L"新しい地形"),
        .folder = "Terrains",
        .note = TrKey(L"シーンの部品「地形」の欄に入れると、その位置に描きます。層の 1 つ目のマテリアルを地形全体に貼ります"),
        .fresh = &NewTerrainBytes,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
    // 書き出したゲームには焼いた形で入れる。
    static const game_production::ExportBaker kBaker{&BakeTerrain};
    registry.Contribute(game_production::kExportBakePoint, kBaker);
}

}  // namespace rm::game_x_terrain
