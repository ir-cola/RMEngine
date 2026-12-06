#pragma once
// 地形 - 草木 (docs/TERRAIN.md 5-3・段階 6)。草木の種類のアセット .rmfoliage の中身と、地形の上へのばらまき方・筆の計算。
// 純粋 (ファイルも GPU も画面も使わない)。tests/TestTerrainFoliage.cpp でテストする。
//
//   種類     .rmfoliage 1 つ = 草木の種類 1 つ (FoliageFile。いくつもの地形で使い回す)。形 (木 / 草)・モデル (空なら板の
//            マテリアルを 2 枚十字に組んだ板)・大きさの幅・向きをばらすか・間隔・当たり (木の幹のカプセル)
//   地形     使う種類の並び (TerrainData::foliage: 番号と .rmfoliage)。区画ごとに、濃さを塗った種類の点ごとの濃さ (8 ビット)
//            と、1 本ずつ置いた草木 (Plant) を持つ
//   濃さ     決まった種の乱数でばらまく (ScatterChunk)。地形の角からの「間隔 m」の格子のマスごとに 1 本の候補を、マスの中の
//            乱数の場所に置き、その場所の濃さ (4 隅の点の濃さを線形に混ぜたもの / 255) x 部品の「草の濃さ」が乱数より大きければ
//            生やす。乱数はマスの番号と種類の番号だけで決まる (同じ地形はいつも同じ草木。区画の分け方によらない)。穴には生やさない
//   並び     区画の中の草木 (濃さで生やしたもの + 1 本ずつ置いたもの) を乱数の順に並べる。遠い区画は先頭から一部だけ描く
//            (FarCount: 描く距離の半分までは全部、その先は描く距離で 0 本へ。減らしても残る草木が飛ばない)
//   筆       草木 (BrushTool::Foliage): 選んだ種類の濃さを 強さ x 重み x 255 だけ増やす。反対 (Shift) で減らす
//            1 本ずつ (BrushTool::Plant): 判子ごとに、筆の中の乱数の場所に 1 本置く。同じ種類の草木から「間隔」より近い所には
//            置かない (濃さで生やした物は数えない)。反対 (Shift) で筆の中の、その種類の 1 本ずつの草木を消す

#include "base/Math.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::terrain {

inline constexpr char kFoliageExtension[] = ".rmfoliage";
inline constexpr char kFoliageKind[] = "rm_engine.foliage";
inline constexpr int kFoliageFormat = 1;

RM_ENUM(Label="草木の形")
enum class FoliageShape {
    RM_ITEM(Label="木") Tree,
    RM_ITEM(Label="草") Grass,
};

RM_STRUCT(Label="草木の種類")
struct FoliageFile {
    RM_PROPERTY() std::string kind = kFoliageKind;  // ファイルの種類 (インスペクターには出ない)
    RM_PROPERTY() int format = kFoliageFormat;
    RM_PROPERTY(Edit, Label="形", Tooltip="木: 1 本ずつモデルとして描き、影を落とし、当たりを付けられます。草: たくさんを束にして描きます (影と当たりは無し)")
    FoliageShape shape = FoliageShape::Tree;
    RM_PROPERTY(Edit, Label="モデル", Tooltip="草木の形のモデル。空なら下の板のマテリアルを 2 枚十字に組んだ板で描きます", AssetKind="model")
    AssetRef model;
    RM_PROPERTY(Edit, Label="板のマテリアル", Tooltip="モデルが空のときの板の見た目 (.rmmat)。絵の透けた所は切り抜きます", AssetKind=".rmmat")
    AssetRef board;
    RM_PROPERTY(Edit, Label="板の幅 (m)", Tooltip="板 1 枚の幅", Min=0.01, Max=100, Step=0.05) float boardWidth = 1.f;
    RM_PROPERTY(Edit, Label="板の高さ (m)", Tooltip="板の高さ (根元が地面)", Min=0.01, Max=100, Step=0.05) float boardHeight = 1.f;
    RM_PROPERTY(Edit, Label="小さいとき", Tooltip="大きさの倍率の下 (1 本ごとに、この間でばらす)", Min=0.01, Max=100, Step=0.05) float scaleMin = 0.8f;
    RM_PROPERTY(Edit, Label="大きいとき", Tooltip="大きさの倍率の上", Min=0.01, Max=100, Step=0.05) float scaleMax = 1.2f;
    RM_PROPERTY(Edit, Label="向きをばらす", Tooltip="1 本ごとに Y の回りの向きを変える") bool randomYaw = true;
    RM_PROPERTY(Edit, Label="間隔 (m)", Tooltip="一番濃く塗った所の、1 本と 1 本の間。「1 本ずつ」はこれより近くに置きません", Min=0.05, Max=100, Step=0.05)
    float spacing = 4.f;
    RM_PROPERTY(Edit, Label="沈める (m)", Tooltip="根元を地面の下へ下げる (坂で根元が浮かないように)", Min=0, Max=10, Step=0.05) float sink = 0.f;
    RM_PROPERTY(Edit, Label="当たりを付ける", Tooltip="木の幹に当たりのカプセルを付ける (木だけ。濃さで生やした木にも付きます)") bool collision = true;
    RM_PROPERTY(Edit, Label="幹の半径 (m)", Tooltip="当たりのカプセルの半径 (大きさの倍率を掛けます)", Min=0.01, Max=20, Step=0.05) float trunkRadius = 0.3f;
    RM_PROPERTY(Edit, Label="幹の高さ (m)", Tooltip="当たりのカプセルの高さ (大きさの倍率を掛けます)", Min=0.1, Max=200, Step=0.1) float trunkHeight = 4.f;
};

// .rmfoliage の中身 -> FoliageFile。JSON でない・草木のファイルでない・新しい形式: nullopt と *error (日本語)。
std::optional<FoliageFile> ReadFoliageFile(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteFoliageFile(const FoliageFile& file, const reflect::Unknowns* unknowns = nullptr);

// 区画の中の草木の番号 `id` の場所 (foliage の中。無い: -1)。
int ChunkFoliageSlot(const TerrainChunk& c, int id);
// 区画に種類 `id` の濃さを持たせる (足した種類の濃さは 0)。その場所。
int EnsureChunkFoliage(TerrainChunk& c, int id);
// どの点でも 0 の種類を外す (全部外れたら foliage・density が空)。
void TidyFoliage(TerrainChunk& c);
// 点 (px, pz) の種類 `id` の濃さ (0..255。地形の外の点は一番近い端の点)。
uint8_t PointDensity(const TerrainData& t, int id, int px, int pz);
// 地形の中の (x, z) (m) の種類 `id` の濃さ (0..1。4 隅の点の濃さを線形に混ぜたもの)。外: 0。
float DensityAt(const TerrainData& t, int id, float x, float z);

// 生やした草木 1 本 (地形の角から。y は根元の高さ: 地面 - 沈める)。
struct PlantPlace {
    float x = 0, y = 0, z = 0;
    float yaw = 0, scale = 1;
    bool operator==(const PlantPlace&) const = default;
};
// 区画 (cx, cz) の種類 `id` の草木 (濃さで生やしたもの + 1 本ずつ置いたもの) を乱数の順に。`amount`: 濃さに掛ける倍率
// (部品の「草の濃さ」)。高さは地面 (穴の所の 1 本ずつの草木は描かない)。
std::vector<PlantPlace> ScatterChunk(const TerrainData& t, int cx, int cz, int id, const FoliageFile& kind, float amount = 1.f);
// 区画に、全部で `total` 本のうち何本描くか。`distance`: カメラから区画の箱まで (m)、`drawDistance`: 描く距離 (m)。
uint32_t FarCount(uint32_t total, float distance, float drawDistance);
// 生やした草木 1 本の、草木の空間 -> 地形の空間の行列 (大きさ・Y の回りの向き・場所。草の束の頂点シェーダーと同じ回し方)。
space3d::Mat4 PlantMatrix(const PlantPlace& p);

// 草の揺れ (段階 9): 風 `wind` (m/s、ワールドの x z) と部品の「草の揺れ」`sway` (0..1) から、曲げる向き × 強さ (草の高さの
// 何倍まで横へ動くか) と揺れの速さ (1 秒の回数)。無風でも `sway` の分だけそよぐ (向きは北東)。風が強いほど強く速い
// (kWindFull m/s で一番)。`sway` が 0: 揺らさない。
inline constexpr float kWindFull = 12.f;
struct GrassSway {
    Vec2 bend{0, 0};
    float speed = 0;
};
GrassSway SwayOf(Vec2 wind, float sway);

// 種類を足す (新しい番号: 今の一番大きい番号 + 1)。kMaxFoliage ある: nullopt。
std::optional<int> AddFoliage(TerrainData& t, const AssetRef& kind);
// 種類を消す: どの区画でも、その種類の濃さと 1 本ずつの草木を消す (変わった区画は新しい写し)。無い番号: false。
bool RemoveFoliage(TerrainData& t, int id);

}  // namespace rm::terrain
