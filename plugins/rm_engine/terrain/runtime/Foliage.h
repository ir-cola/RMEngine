#pragma once
// 地形 - 草木 (docs/TERRAIN.md 5-3・段階 6)。草木の種類のアセット .rmfoliage の中身と、地形の上へのばらまき方・筆の計算。
// 純粋 (ファイルも GPU も画面も使わない)。tests/TestTerrainFoliage.cpp でテストする。
//
//   種類     .rmfoliage 1 つ = 草木の種類 1 つ (FoliageFile。いくつもの地形で使い回す)。形 (木 / 草)・モデル (空なら板の
//            マテリアルを 2 枚十字に組んだ板。草は「葉」: 曲がった葉の束を作る)・大きさの幅・向きをばらすか・間隔・当たり (木の
//            幹のカプセル)
//   葉       モデルが空の草 (GrassMake::Blades): 根元が太く先のとがった、上へ行くほど外へ曲がる葉を何枚か、向きと傾きを
//            ばらして束にした形 (GrassTuftMesh)。絵は使わず (切り抜きのギザギザが出ない)、葉の色の絵 (GrassBladePixels:
//            根元が暗く先が明るい・葉ごとに少し違う色合い) に「葉の色」を掛ける
//   地形     使う種類の並び (TerrainData::foliage: 番号と .rmfoliage)。区画ごとに、濃さを塗った種類の点ごとの濃さ (8 ビット)
//            と、1 本ずつ置いた草木 (Plant) を持つ
//   濃さ     決まった種の乱数でばらまく (ScatterChunk)。地形の角からの「間隔 m」の格子のマスごとに 1 本の候補を、マスの中の
//            乱数の場所に置き、その場所の濃さ (4 隅の点の濃さを線形に混ぜたもの / 255) x 部品の「草の濃さ」が乱数より大きければ
//            生やす。乱数はマスの番号と種類の番号だけで決まる (同じ地形はいつも同じ草木。区画の分け方によらない)。穴には生やさない
//   並び     区画の中の草木 (濃さで生やしたもの + 1 本ずつ置いたもの) を乱数の順に並べる。遠い区画は先頭から一部だけ描く
//            (FarCount: 描く距離の半分までは全部、その先は描く距離で 0 本へ。減らしても残る草木が飛ばない)
//   粗い草   部品の「草を粗くする距離」N (0: 使わない): N m から先は 1 段 (GrassThinLevel: N で 1・2N で 2・4N で 3 ..)
//            ごとに束の数を 1/4 にし、根元の散らばりを 2 倍・葉の幅を 2^1.7 = 3.2 倍にした束 (GrassTuftMesh の `spread`) で描く
//            (2 倍だと遠い丘で地面が透け、草がまばらな点に見えた)。画面の上の束の数がどの距離でもほぼ同じになるので、見渡す限りの草を軽く描ける
//   筆       草木 (BrushTool::Foliage): 選んだ種類の濃さを 強さ x 重み x 255 だけ増やす。反対 (Shift) で減らす
//            1 本ずつ (BrushTool::Plant): 判子ごとに、筆の中の乱数の場所に 1 本置く。同じ種類の草木から「間隔」より近い所には
//            置かない (濃さで生やした物は数えない)。反対 (Shift) で筆の中の、その種類の 1 本ずつの草木を消す

#include "base/Math.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/Mesh.h"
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

RM_ENUM(Label="草の作り方")
enum class GrassMake {
    RM_ITEM(Label="曲がった葉") Blades,
    RM_ITEM(Label="十字の板") Boards,
};

RM_STRUCT(Label="草木の種類")
struct FoliageFile {
    RM_PROPERTY() std::string kind = kFoliageKind;  // ファイルの種類 (インスペクターには出ない)
    RM_PROPERTY() int format = kFoliageFormat;
    RM_PROPERTY(Edit, Label="形", Tooltip="木: 1 本ずつモデルとして描き、影を落とし、当たりを付けられます。草: たくさんを束にして描きます (影と当たりは無し)")
    FoliageShape shape = FoliageShape::Tree;
    RM_PROPERTY(Edit, Label="モデル", Tooltip="草木の形のモデル。空なら、草は下の「草の作り方」で、木は下の板のマテリアルを 2 枚十字に組んだ板で描きます", AssetKind="model")
    AssetRef model;
    RM_PROPERTY(Edit, Label="草の作り方", Tooltip="モデルが空の草の形。曲がった葉: 根元が太く先のとがった、曲がった葉を束にして作ります (絵は要りません)。十字の板: 板のマテリアルを 2 枚十字に組んだ板", ShowIf="shape=Grass")
    GrassMake grassMake = GrassMake::Blades;
    RM_PROPERTY(Edit, Label="葉の色", Tooltip="葉の色。根元は暗く、先は少し明るくなり、葉ごとに少し色合いが違います", ShowIf="shape=Grass&grassMake=Blades")
    Color bladeColor{0.42f, 0.66f, 0.24f, 1};
    RM_PROPERTY(Edit, Label="葉の数", Tooltip="束 1 つの葉の枚数 (多いほど濃く見え、少し重くなります)", Min=1, Max=48, ShowIf="shape=Grass&grassMake=Blades") int blades = 14;
    RM_PROPERTY(Edit, Label="葉の太さ", Tooltip="葉 1 枚の幅の倍率 (1: 高さに合った幅。小さいほど細い葉。細い葉をたくさんにすると本物の草に近くなります)", Min=0.1, Max=3, Step=0.05, ShowIf="shape=Grass&grassMake=Blades")
    float bladeThickness = 1.f;
    RM_PROPERTY(Edit, Label="色のばらつき", Tooltip="1 本 (束 1 つ) ごとに、明るさと黄色みを少しずつ変えます (0: 全部同じ色。1: 一番ばらつく)", Min=0, Max=1, Step=0.05, ShowIf="shape=Grass")
    float colorVariation = 0.f;
    RM_PROPERTY(Edit, Label="板のマテリアル", Tooltip="モデルが空のときの板の見た目 (.rmmat)。絵の透けた所は切り抜きます (草の「曲がった葉」では使いません)", AssetKind=".rmmat")
    AssetRef board;
    RM_PROPERTY(Edit, Label="幅 (m)", Tooltip="モデルが空のときの形の幅。板: 板 1 枚の幅。葉: 葉の束の広がり (差し渡し)", Min=0.01, Max=100, Step=0.05) float boardWidth = 1.f;
    RM_PROPERTY(Edit, Label="高さ (m)", Tooltip="モデルが空のときの形の高さ (根元が地面)。葉: 一番高い葉の高さ", Min=0.01, Max=100, Step=0.05) float boardHeight = 1.f;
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
// (部品の「草の濃さ」)。高さは地面 (穴の所の 1 本ずつの草木は描かない)。`thin`: 粗い草の段。0 でなければ、全部の並びの先頭の
// およそ 1 / 4^thin だけを作る (全部を作って先頭から取ったものと同じ。遠い区画を速く・小さく)。
std::vector<PlantPlace> ScatterChunk(const TerrainData& t, int cx, int cz, int id, const FoliageFile& kind, float amount = 1.f, int thin = 0);
// 粗い草の段 (0: そのまま .. kMaxGrassThin)。`distance`: カメラから (m)、`from`: 粗くし始める距離 (m。0 以下・数でない: いつも 0)。
inline constexpr int kMaxGrassThin = 5;
int GrassThinLevel(float distance, float from);
// 粗さの段を `levels` だけ上げたときの束の数 (1 段ごとに 1/4。切り上げ)。
uint32_t ThinCount(uint32_t total, int levels);
// 区画に、全部で `total` 本のうち何本描くか。`distance`: カメラから区画の箱まで (m)、`drawDistance`: 描く距離 (m)。
uint32_t FarCount(uint32_t total, float distance, float drawDistance);
// 遠くの草の葉を減らす量 (docs/FIX_LIST.md 5-f。草の重さは葉の数で決まる)。地形の部品の「遠くの草の葉を減らす」と、遊ぶ人の
// 画質の「草の量」で決まる (game_x_terrain の GrassCutOf)。
enum class GrassBladeCut { None, Some, More };
// 葉の束の葉の数: 種類の葉の数 `blades` を、束の細かさの段 `lod` (0: 一番近い・1: その次・2: その先と粗い草) と `cut` で減らした物
// (1 以上)。Some: 段 1 で 1/2・段 2 で 1/4。More: 段 1 で 1/4・段 2 で 1/8。None・段 0: そのまま (近くの草は変えない)。
int GrassLodBlades(int blades, int lod, GrassBladeCut cut);
// 葉を `blades` 枚から `fewer` 枚に減らしたときの、葉の幅の倍率 (√(blades / fewer): 束を上から見て埋まる広さをほぼ保つ)。
float GrassLodWiden(int blades, int fewer);
// 生やした草木 1 本の、草木の空間 -> 地形の空間の行列 (大きさ・Y の回りの向き・場所。草の束の頂点シェーダーと同じ回し方)。
space3d::Mat4 PlantMatrix(const PlantPlace& p);

// 葉の束 (モデルが空の草: GrassMake::Blades) の形。根元が原点・上が +Y。`width`: 束の広がり (差し渡し m)、`height`: 一番高い
// 葉の高さ (m)、`blades`: 葉の数 (1..kMaxBlades)、`thickness`: 葉の幅の倍率 (0.1..3。数でない: 1)、
// `segments`: 葉 1 枚の段の数 (1..kMaxBladeSegments。近くは多く、遠くは少なく:
// 段の数が違っても同じ葉は同じ所・同じ向き・同じ高さ)。葉は根元が太く先がとがり (先は 1 点)、上へ行くほど外へ曲がる。
// 葉ごとの向き・傾き・高さ・根元の場所は決まった乱数 (同じ数ならいつも同じ形)。葉 1 枚 = 三角形 2 x segments - 1 個。
// `spread` (1 以上): 粗い草の束。根元を束の広がりの `spread` 倍の円にばらまき、葉の幅を `spread`^1.7 倍にする (高さと曲がりは同じ)。
// uv: u = その葉の色の列 (kBladeTints 列のどれかの真ん中)、v = 1 (根元) .. 0 (先)。法線: 葉の面に垂直な向きを上へ寄せたもの
// (いつも上向き: 草は上からの光で明るい)。部品 1 つ (材質 0)。数がおかしい (0 以下・数でない): 空のメッシュ。
inline constexpr int kMaxBlades = 64, kMaxBladeSegments = 8;
space3d::MeshData GrassTuftMesh(float width, float height, int blades, int segments, float thickness = 1.f, float spread = 1.f);
// 葉の色の絵 (kBladeTints x kBladeRows の RGBA。sRGB の色の絵)。列 = 葉ごとの色合い (明るさと黄色み)、行 = 上 (葉の先:
// 明るい) から下 (根元: 暗い)。葉の色 (材質の色) に掛ける。
inline constexpr int kBladeTints = 8, kBladeRows = 32;
std::vector<uint8_t> GrassBladePixels();

// 草 1 本 (束 1 つ) の色の掛け算 (種類の「色のばらつき」。画面の色に掛ける rgb)。場所 (x, z) だけで決まる乱数で、明るさを
// 1 ± 0.25 x `strength`、黄色み (赤を上げ青を下げる) を 0..0.3 x `strength` だけ変える。`strength` は 0..1 に収める
// (数でない: 0)。0: いつも (1, 1, 1) (今までと同じ色)。同じ場所はいつも同じ色 (区画を作り直しても・粗い段でも)。
inline constexpr float kTintLight = 0.25f, kTintWarm = 0.3f;
Vec3 PlantTint(float x, float z, float strength);

// 草の揺れ (段階 9): 風 `wind` (m/s、ワールドの x z) と部品の「草の揺れ」`sway` (0..1) から、曲げる向き × 強さ (草の高さの
// 何倍まで横へ動くか) と揺れの速さ (1 秒の回数)。無風でも `sway` の分だけそよぐ (向きは北東)。風が強いほど強く速い
// (kWindFull m/s で一番)。`sway` が 0: 揺らさない。
inline constexpr float kWindFull = 12.f;
struct GrassSway {
    Vec2 bend{0, 0};
    float speed = 0;
};
GrassSway SwayOf(Vec2 wind, float sway);
// 草を揺らす風: 天候の風 `weather` (m/s) があればそれ。無ければ部品「地形」の「草の風」: 強さ `speed` (m/s、0..100) で、
// 向き `directionDegrees` (風が吹いていく向き。0: +Z、90: +X) へ。数でない・負: 0 (無風)。
Vec2 GrassWind(Vec2 weather, float speed, float directionDegrees);

// 種類を足す (新しい番号: 今の一番大きい番号 + 1)。kMaxFoliage ある: nullopt。
std::optional<int> AddFoliage(TerrainData& t, const AssetRef& kind);
// 種類を消す: どの区画でも、その種類の濃さと 1 本ずつの草木を消す (変わった区画は新しい写し)。無い番号: false。
bool RemoveFoliage(TerrainData& t, int id);

}  // namespace rm::terrain
