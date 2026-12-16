#pragma once
// ゲーム制作 × 形の加工 - シーンの物を斬って 2 つの物にする (設計 docs/SLICE.md 4・5 章)。
//
//   1 SourceOf      物のメッシュ (3D モデル・単純な形・前に斬ったかけら) を、その物の空間の MeshData にする
//   2 CutSource     ワールドの刃で斬る: 形をワールドへ写して斬り (大きさが軸ごとに違っても刃の形がゆがまない)、
//                   物の空間へ戻し、かけらごとに真ん中を原点にする
//   3 SplitEntity   元の物を裏のかけらに、コピーを表のかけらにする (子はその位置の側へ。ワールドの位置は変えない)。
//                   形をどう置くか (Play: その場で作った形 / エディター: .glb のアセット) は呼ぶ側が決める
//
// Play の中の斬る (スクリプトと刃) は 1〜3 と物理 (重さを体積で分ける・離す) とイベント "Sliced" を合わせた CutInPlay。

#include "base/Math.h"
#include "base/Ref.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/mesh_edit/runtime/Slice.h"
#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace rm::game_production {
struct AssetAccess;
struct ScriptWorld;
}  // namespace rm::game_production

namespace rm::game_x_mesh_edit {

struct Sliceable;
struct SliceBlade;

// 3D モデルのアセットの形 (読めない: nullopt)。
using ModelLoader = std::function<std::optional<space3d::MeshData>(const AssetRef& model)>;

// 斬る前の形 (物の空間)。
struct SliceSource {
    space3d::MeshData mesh;
    AssetRef model;           // 元の 3D モデル (単純な形から: 空)
    int modelMaterials = 0;   // 元のモデルのマテリアルの数 (描き手がその絵を使う)
    int capMaterial = -1;     // 前に斬ってできた切り口のマテリアル (-1: まだ無い。最後に足す)
    int cuts = 0;             // 何回斬ってできた形か
};
// 物 `entity` のメッシュの部品の形。無い・形を読めない・骨で動く物: nullopt (*why に理由)。
std::optional<SliceSource> SourceOf(const game_production::Scene& scene, int entity, const ModelLoader& models, std::string* why);

// 刃 (ワールド) と、それが斬る範囲 (reach: 線の向きの半分の幅・depth: 伸ばす向きの半分の幅。0: どこまでも)。
struct WorldBlade {
    mesh_edit::Blade blade;
    float reach = 0;
    float depth = 0;
};
// 部品「刃」の物 `entity` の刃 (その物のワールドの位置と向き: X = 線・Y = 表・Z = 伸ばす向き)。
WorldBlade BladeOfEntity(const game_production::Scene& scene, int entity, const SliceBlade& blade);
// 刃の範囲が、`world` に置いた境界の箱 (min..max) に入るか (箱の角が刃の両側にあり、範囲と重なる)。
bool BladeTouches(const WorldBlade& blade, const space3d::Mat4& world, Vec3 min, Vec3 max);

struct SlicedPieces {
    space3d::MeshData front, back;   // 物の空間 (それぞれの真ん中が原点)
    Vec3 frontCenter{}, backCenter{};  // 物の空間で、それぞれの原点が元のどこか
    float frontVolume = 0, backVolume = 0;  // ワールドの体積 (m³。閉じていない形では目安)
    int capMaterial = -1;
    bool capped = false;
};
// `source` を `world` に置いて `blade` で斬る。`cutTile`: 切り口の模様の大きさ (m)。斬れない: nullopt。
std::optional<SlicedPieces> CutSource(const SliceSource& source, const space3d::Mat4& world, const mesh_edit::Blade& blade, float cutTile);

// かけらの形を物に置く (メッシュの部品を変える)。`front`: 表のかけらか。
using PlacePiece = std::function<void(game_production::Scene& scene, int entity, space3d::MeshData mesh, bool front)>;
struct SplitResult {
    int front = 0, back = 0;  // 表のかけら (新しい物)・裏のかけら (元の物)
};
// 元の物を裏のかけら、すぐ後ろに作るコピーを表のかけらにする。どちらも真ん中が Transform の位置になる (子は動かない)。
// 元の子は、ワールドの位置が刃の表にあるものを表のかけらへ移す。`keepComponent`: コピーに残す部品 (false: 外す。スクリプト)。
SplitResult SplitEntity(game_production::Scene& scene, int entity, SlicedPieces pieces, const mesh_edit::Blade& blade,
                        const std::function<bool(std::string_view type)>& keepComponent, const PlacePiece& place);

// --- Play の中 ---------------------------------------------------------------------------------------
// Play のシーンの斬る道具 (システムが覚えたアセットの読み方と、読んだモデルの形)。
struct PlaySlicer;
PlaySlicer& PlaySlicerOf(game_production::Scene& scene);
// システムが毎回渡すアセットの読み方を覚える (スクリプトの中で斬るときにモデルを読む)。
void RememberAssets(game_production::Scene& scene, const game_production::AssetAccess* assets);
// Play の中で、部品「斬れる」の付いた物 `entity` を斬る (斬れる回数・物理・イベント "Sliced"・小さすぎるかけら)。
// `world`: スクリプトの世界 (null: イベントを送らず、小さすぎるかけらはすぐ消す)。斬れない: 両方 0。
SplitResult CutInPlay(game_production::Scene& scene, game_production::ScriptWorld* world, int entity, const WorldBlade& blade);
// 刃の範囲に入る、斬れる物すべてを斬る (`target` があればそれだけ)。斬れた物の数。`out`: 表と裏の物 (null: 要らない)。
int CutAllInPlay(game_production::Scene& scene, game_production::ScriptWorld* world, const WorldBlade& blade, int target,
                 std::vector<SplitResult>* out);

}  // namespace rm::game_x_mesh_edit
