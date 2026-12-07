#include "rm_engine/game_x_terrain/editor/Connector.h"

#include "base/FileName.h"
#include "base/Log.h"
#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "editor/assets/AssetAction.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/GameExport.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_3d/editor/SceneTool.h"
#include "rm_engine/game_x_terrain/editor/TerrainEdit.h"
#include "rm_engine/game_x_terrain/editor/TerrainTab.h"
#include "rm_engine/game_x_terrain/editor/TerrainTool.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <filesystem>
#include <format>
#include <string>
#include <tuple>
#include <vector>

namespace rm::game_x_terrain {

namespace {

using game_production::Scene;

// 地形の絵 (runtime/TerrainDraw.cpp) がプロファイラーに付ける区切りの名前。
// ここに並べるのは、tools/check_lang.ps1 に英語の足し忘れを見つけさせるため (訳はプロファイラーが出すときに引く)。
[[maybe_unused]] const wchar_t* const kProfileNames[] = {editor::TrKey(L"地形の重みの絵"), editor::TrKey(L"地形の高さの絵"),
                                                         editor::TrKey(L"地形の節を選ぶ"), editor::TrKey(L"地形の区画のメッシュ")};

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
    const AssetRef ref = CreateTerrainFile(*h.host, std::move(entityName));
    if (ref.Empty()) return;
    h.edit("新しい地形を作る", [entity, ref](Scene& scene) {
        game_production::SceneEntity* e = scene.Find(entity);
        game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<TerrainRenderer>().name) : nullptr;
        if (c && c->Known()) static_cast<TerrainRenderer*>(c->value.Get())->terrain = ref;
    });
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

// 追加 ▸ 3D オブジェクト ▸ 地形: 部品「地形」の付いたエンティティ (Undo の 1 件はゲーム制作が積む)。地形のファイルはインスペクターで作る。
int MakeTerrain(Scene& scene, int parent, size_t index) { return MakeTerrainEntity(scene, parent, index); }

// 書き出し: .rmterrain を読んで解き、焼いた形 (TERR・HGHT・HOLE) で Baked/<id>.rmterrain に。
game_production::BakeResult BakeTerrain(const game_production::ExportAsset& a, game_production::ExportBaked& out, std::string* error) {
    if (asset::Extension(PathToUtf8(a.file.filename())) != terrain::kTerrainExtension) return game_production::BakeResult::NotMine;
    std::string why;
    const auto bytes = platform::ReadFileBytes(a.file, &why);
    const auto file = bytes ? terrain::ReadTerrainFile(*bytes, &why) : std::nullopt;
    const auto data = file ? terrain::DecodeSplitTerrain(
                                 *file,
                                 [&a](int x, int z) {
                                     std::string err;
                                     return platform::ReadFileBytes(ChunkPartFile(a.file, x, z), &err);
                                 },
                                 &why)
                           : std::nullopt;
    if (!data) {
        if (error) *error = std::format("地形 {} を読めません: {}", a.rel, why);
        return game_production::BakeResult::Failed;
    }
    out.path = "Baked/" + a.id + terrain::kTerrainExtension;
    if (terrain::StreamWhenBaked(data->size)) {
        // 大きい地形 (段階 10): 見出し (粗い高さ) と区画 1 つずつ。ゲームはカメラに近い区画から順に読む。
        out.files.push_back({out.path, terrain::WriteBakedTerrainHeader(*data)});
        for (const auto& c : data->chunks) out.files.push_back({BakedPartPath(a.id, c->x, c->z), terrain::WriteBakedChunk(*data, *c)});
        out.note = std::format("地形を焼きました: {} ({} x {} 区画・区画を順に読む)", a.rel, data->size.chunksX, data->size.chunksZ);
    } else {
        out.files.push_back({out.path, terrain::WriteBakedTerrain(*data)});
        out.note = std::format("地形を焼きました: {} ({} x {} 区画)", a.rel, data->size.chunksX, data->size.chunksZ);
    }
    return game_production::BakeResult::Done;
}

// アセットのパネルの右クリック「高さの絵から地形を作る」: 絵と同じフォルダに <絵の名前>.rmterrain (1 画素 = 1 点・マス 1 m)。
void MakeTerrainFromImage(const editor::AssetActionContext& ctx) {
    std::string why;
    const auto image = ReadHeightImageFile(ctx.file, &why);
    if (!image) {
        log::Warn("高さの絵 {} を読めません: {}", PathToUtf8(ctx.file), why);
        return;
    }
    // 区画は区画のファイルに (段階 10): 先に全部の中身を作り、見出しのファイルを作ってからその隣に置く。
    StoredTerrain made;
    made.data = TerrainFromImage(*image);
    made.editable = true;
    std::vector<std::tuple<int, int, std::string>> parts;
    const std::string head = TerrainStore::Write(made, [&parts](int x, int z, std::string_view bytes) {
        parts.emplace_back(x, z, std::string(bytes));
        return true;
    });
    std::filesystem::path file;
    std::wstring problem = ctx.newFile(PathToUtf8(ctx.file.stem()), terrain::kTerrainExtension, head, &file);
    if (problem.empty()) {
        const TerrainStore::PartWriter write = PartWriterFor(file);
        for (const auto& [x, z, bytes] : parts) {
            if (!write || !write(x, z, bytes)) {
                problem = editor::Tr(L"地形の区画のファイルを書けませんでした");
                break;
            }
        }
    }
    if (!problem.empty()) {
        log::Warn("高さの絵から地形を作れません: {}", WideToUtf8(problem));
        return;
    }
    log::Info("高さの絵 {} ({} x {} 画素) から地形を作りました", PathToUtf8(ctx.file.filename()), image->width, image->height);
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
        .note = TrKey(L"シーンの部品「地形」の欄に入れると、その位置に描きます。層 (マテリアル) は「地形」タブの「塗る」で塗り分けます"),
        .fresh = &NewTerrainBytes,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
    // 「作成 ▸ 草木の種類」とインスペクター (段階 6: 地形の「草木」が指す)。
    static const editor::AssetFileType kFoliage{
        .extension = terrain::kFoliageExtension,
        .kind = terrain::kFoliageKind,
        .type = &reflect::TypeOf<terrain::FoliageFile>,
        .label = TrKey(L"草木の種類"),
        .newName = TrKey(L"新しい草木"),
        .folder = "Foliage",
        .note = TrKey(L"地形の「草木」に入れると、「地形」タブの「草木」「1 本ずつ」で地面に生やせます"),
        .fresh = &NewFoliageBytes,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFoliage);
    // 高さの絵 (16 ビットの PNG・RAW) の右クリックで、新しい地形 (段階 9)。
    static const editor::AssetAction kFromImage{".png,.raw,.r16", TrKey(L"高さの絵から地形を作る"), &MakeTerrainFromImage};
    registry.Contribute(editor::kAssetActionPoint, kFromImage);
    // 書き出したゲームには焼いた形で入れる。
    static const game_production::ExportBaker kBaker{&BakeTerrain};
    registry.Contribute(game_production::kExportBakePoint, kBaker);
    // 「地形」タブ (道具と筆の設定・大きさ・高さの範囲) と、シーンビューの筆 (ゲーム制作 × 3D の口 scene_tool)。
    static const game_production::ViewPanelInfo kTab{"terrain", TrKey(L"地形"), &CreateTerrainTab};
    registry.Contribute(game_production::kViewPanelPoint, kTab);
    static const game_x_3d::SceneToolInfo kTool{&CreateTerrainTool};
    registry.Contribute(game_x_3d::kSceneToolPoint, kTool);
}

}  // namespace rm::game_x_terrain
