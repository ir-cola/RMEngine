#pragma once
// 天候 - 降るもの (雨と雪) と 濡れ を、GPU が描く形で (WeatherDraw.h): 数値と HLSL - 粒と雪片
// (それ専用の ExtraDraw) と、雨が届いた所を濡れて見せる、すべての面への働き (3D 空間の
// RenderFrame::surface)。どちらも 3D 空間の 向きの地図 (落ちる向きから見たコライダー:
// RendererShaders.h の MapPast) を読む。

#include "base/Math.h"
#include "rm_engine/weather/runtime/Weather.h"
#include "rm_engine/weather/runtime/WeatherPlace.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rm::weather {

// 目のまわりに降る雨か雪: 目と一緒に動く箱の中の粒 / 雪片 (落ちる間、それぞれが世界での場所を
// 保つ。一方の面から出て、反対側から入る)。ソリッドなものの後に深度テストつきで描く。
// それぞれ頂点シェーダーが自分の番号から作る (バッファなし)。目の近くと箱の端では薄い。
struct Precipitation {
    enum class Kind : uint8_t { Rain, Snow };
    Kind kind = Kind::Rain;
    float amount = 0;              // 0 .. 1: なし .. kMaxRaindrops / kMaxSnowflakes (雨は、各粒がどれだけ重く見えるかも)
    float seconds = 0;             // 落ちる時間 (止まっているとき: そこで宙に浮く)
    Color light{1, 1, 1, 1};       // それらを照らす光 (リニア)
    float windX = 0, windZ = 0;    // 今の風 (m/s、ワールド)
    float driftX = 0, driftZ = 0;  // 風が運んだ距離 (ワールド単位)
    int map = -1;                  // 落ちる向きの 向きの地図 (-1: なし - 当たるものがない)
    float lying = 0;               // 雪: 積もっている雪の深さ (m)。雪片はその上に落ちる (当たるものの面より上)
    // 場所ごとの降り方 (WeatherPlace.h) を見る: 粒ごとに、その場所の割合で出る (雨: 1 - 雪の割合)。
    bool placed = false;
    float base = 0;  // (場所ごと) 分ける前の今の降水量: その場所で降る量 = max(base x 倍率, その場所だけ降る量)
};
// (2026-11-20: 4 倍に - 一番強い雨が軽く感じた。嵐は雨の壁)
// (2026-11-20 また: 雨は減らす - どしゃぶりは粒より霧。雪はずっと多く)
inline constexpr uint32_t kMaxRaindrops = 40000;
inline constexpr uint32_t kMaxSnowflakes = 90000;
// 1 粒は角 4 つ (三角形 2 つ: 0-1-2 と 0-2-3)。角の番号の並び (6 つずつ) を 1 度だけ作って使い回す: 角ごとの
// 頂点シェーダー (向きの地図を読む: 重い) が、1 粒 6 回ではなく 4 回で済む (2026-12-17。docs/FIX_LIST.md 1 の 5)。
inline constexpr uint32_t kMostFallQuads = kMaxRaindrops > kMaxSnowflakes ? kMaxRaindrops : kMaxSnowflakes;
std::vector<uint32_t> FallQuadIndices(uint32_t quads);
inline constexpr float kRainBox = 24.f;  // 箱の一辺 (ワールド単位)
inline constexpr float kSnowBox = 18.f;
// 風の流れはここまで来ると 0 からやり直す (ワールド単位): 両方の箱の倍数 (そこでは見た目が
// 同じ) で、雲の飛びがめったに起きないほど遠く (大きな嵐で: 何時間も)。
inline constexpr float kDriftWrap = kRainBox * kSnowBox * 400.f;
// 量に応じて何個描くか (0 .. 最大): 少しなら少なく (数粒: ぽつぽつ)、嵐に向かって量より
// 速く増える。
uint32_t PrecipitationCount(const Precipitation& p);

// どう落ちるか: 少なくとも `least` m/s で下へ (各粒 / 雪片はさらに最大 `spread` 速く)、横には
// 風の速さの `carried` だけ。シェーダーにこれらを渡す。
struct FallSpeed {
    float least, spread, carried;
};
FallSpeed FallOf(Precipitation::Kind kind);
// 風の中で平均してどちらへ行くか (長さ 1): 当たるものはそこから見る。
Vec3 FallDirection(Precipitation::Kind kind, Vec3 wind);
// 向きの地図の一覧 `ways` の中の、向き `way` (長さ 1) の地図の番号: 同じ向き (向きの差が kSameMapWay 度より小さい) の
// 地図がもうあればそれ、無ければ足す。2026-12-17: 降る雪の向きと積もった雪の向き (WetWay) は同じ向きなのに別の地図で、
// 同じ地図を 2 回描いていた (docs/FIX_LIST.md 1)。
inline constexpr float kSameMapWay = 0.1f;
int MapForWay(std::vector<Vec3>& ways, Vec3 way);

inline constexpr int kPlaceGridPoints = kPlaceGrid * kPlaceGrid;
// 粒と雪片のシェーダー: FallVS / FallPS (vs_4_0 / ps_4_0)。3D 空間の kColorHlsl と
// kDirectionMapHlsl の後。その数値: FallConstants (b4)。
extern const char kFallHlsl[];
struct FallConstants {
    float viewProj[16];
    float eye[4];
    float info[4];   // x: 0 雨 / 1 雪、y: 秒、z: 箱の一辺、w: その 向きの地図 (-1: なし)
    float light[4];  // rgb: それらを照らす光 (リニア)
    float right[4];  // xyz: カメラの右 (ワールド)、w: 雨の強さ (0 .. 1: 粒の見た目)
    float up[4];     // xyz: カメラの上
    float wind[4];   // xy: 今の風 (m/s、ワールドの x z)、zw: 風が運んだ距離
    float fall[4];   // x: 最小の落下 (m/s)、y: それぞれがさらに速くなれる量、z: 風がどれだけ運ぶか
    float place[4];  // 場所ごとの降り方: x: 格子の間隔 (m)、y: 一辺の点の数、z: 1 = 使う。w: 積もった雪の深さ (m。雪片はその上に落ちる)
    float placeSnow[(kPlaceGridPoints + 3) / 4 * 4];  // 格子の点ごとの雪の割合 (行が z、列が x)
};
static_assert(sizeof(FallConstants) % 16 == 0);
static_assert((kPlaceGridPoints + 3) / 4 == 43, "kFallHlsl の precipPlaceSnow[43] と合わせる");

// 濡れ と 積雪: すべての面への働き (3D 空間の RenderFrame::surface: Surface(...)) とその数値 -
// 雨と雪の降り方ごとに、それを見る 向きの地図 (`maps`、-1: なし - 全部開いている)、覆うものの
// 下へどれだけしみこむか、雪がどれだけ深く積もるか (float4 1 + k: 日なた、日陰、地図、
// しみこみ。float4 1 + kWetWays + k: x が雪)。float4 1 + 2 kWetWays: 場所ごとの地図 `place`
// (cells が 0: なし - 向きの濡れと積雪がどこでも同じ。あるとき: その絵 (WetMapTexels) を
// SurfaceTouch::texture に結び、濡れと積雪の量はそちらから読む)。
// 雨と雪が届くかを読む円 (WetOpen の渦巻き) の半径と、地図の形の手前で「届く」から「届かない」へ移る幅 (m)。
// HLSL (WetSurfaceHlsl の kWetReach / kWetSoft) と、3D 空間が焼く割合 (RenderFrame::mapReach) の 1 か所。
inline constexpr float kWetReach = 0.75f, kWetSoft = 0.06f;
extern const char kWetSurfaceHlsl[];
// 面への働きの HLSL の全体: kWetReach / kWetSoft の定義 + kWetSurfaceHlsl (SurfaceTouch::code・RendererShaderText に渡すもの)。
const std::string& WetSurfaceHlsl();
std::vector<float> WetSurfaceData(std::span<const WetWay> ways, std::span<const int> maps, const WetMapInfo& place = {});

// 高さのある 積雪 (RenderFrame::solids): SnowLayerVS / SnowLayerPS。
// RendererShaderText(WetSurfaceHlsl()) の後 - 目のまわりに、kSnowCell のマスを kSnowCells x
// kSnowCells 並べた格子 1 つを真上から見て、インデックスバッファで描く (頂点バッファなし)。
// 足跡: SnowTrailVS / SnowTrailPS (同じ方法): 目のまわりに、kTrailCell のマスを kTrailCells x
// kTrailCells 並べた絵。各フレームで前のフレームから描く (2 枚。R32G32B32A32_FLOAT)。
// 積雪の HLSL。`baked`: 雪の面を GPU で 1 回だけ計算して取っておく (Compute Shader 5.0: SnowCornersCS・SnowPointsCS・
// SnowTrianglesCS と、描く SnowMeshVS / SnowMeshPS)。そうでなければ描くたびに頂点ごとに計算する (SnowLayerVS / SnowLayerPS)。
// 面の点の式 (PointAt) は同じ 1 つ。
std::string SnowLayerHlsl(bool baked);
extern const char kSnowTrailHlsl[];
inline constexpr uint32_t kSnowCells = 384;
inline constexpr float kSnowCell = 0.125f;  // (48 m)
// 格子の外にも角を計算しておく幅 (角の数): 足場の端を 1.5 m 先まで探す (DropDistances)。
inline constexpr uint32_t kSnowBorder = 12;
inline constexpr uint32_t kSnowPointBytes = 32;  // HLSL の SnowPoint
// 積雪の格子の 1 マスの番号の数: 対角線 "/" で分けた三角形 2 つ (c, c+1, c+side / c+side, c+1, c+side+1) と、"\" で分けた
// 2 つ (c, c+1, c+side+1 / c, c+side+1, c+side) をこの順に。SnowLayerPS が SV_PrimitiveID (マス = id / 4、"\" = id & 2) で
// マスごとにどちらか一方を残す (SnowLayerBackslash)。
inline constexpr uint32_t kSnowLayerIndicesPerCell = 12;
// 一辺 `cells` マスの積雪の格子の番号 (頂点は行ごとに番号を振る: 一辺 cells + 1 個。マスは行ごと、z の小さい行から)。
std::vector<uint32_t> SnowLayerIndices(uint32_t cells);
inline constexpr uint32_t kTrailCells = 512;
inline constexpr float kTrailCell = 0.09375f;  // (48 m)
struct SnowLayerConstants {
    float grid[4];       // xy: 格子の角 (ワールドの x z、ちょうどのマス単位)、z: 1 マス (m)、w: 1 辺のマス数
    float info[4];       // x: まっすぐ下の地図、y: その線が始まる所 (ワールドの y: 目)
    float snow[4][4];    // 各降り方: x: その雪 (m)、y: その 向きの地図 (-1: なし)
    float trail[4];      // 足跡: xy: 最初のマス (ワールドの x z)、z: 1 マス (m)、w: 1 辺のマス数 (0: なし)
    float trailMore[4];  // x: 足跡の数のうちどれか
    float place[4];      // 場所ごとの地図: xy 最初のマスの角 (ワールドの x z)、z: 1 マス (m)、w: 一辺のマス数 (0: なし)
};
// 取っておいた雪の面をそのまま使えるか: 前に計算したときの数 `a` と今の `b` が同じ (info.y = 目の高さは見ない: 地面の高さは
// 同じ所に出る)。地図の中身 (ExtraDrawContext::directionMapStamps) は別に比べる。
bool SameSnow(const SnowLayerConstants& a, const SnowLayerConstants& b);
static_assert(sizeof(SnowLayerConstants) % 16 == 0);
struct SnowTrailConstants {
    float trail[4];  // SnowLayerConstants::trail と同じ
    float more[4];   // x: 数のうちどれか、y: 今どれだけ埋まるか (m)、z: 上向きの線が始まる所 (ワールドの y)、w: 下からの地図
};
static_assert(sizeof(SnowTrailConstants) % 16 == 0);
// `eye` のまわりに積もる雪: `downMap` (まっすぐ下) が見るものの上に、`ways` (`maps` で見る) が
// 残した分の深さで (`place` があるとき: その地図の場所ごとの深さで)。`trails` のとき足跡を読む。
SnowLayerConstants SnowLayerOf(Vec3 eye, std::span<const WetWay> ways, std::span<const int> maps, int downMap, uint32_t trailCount, bool trails,
                               const WetMapInfo& place = {});
// 足跡のフレーム: 前から `fill` m 埋まった。`upMap`: 動く形を下から見た地図。
SnowTrailConstants SnowTrailOf(Vec3 eye, uint32_t count, float fill, int upMap);

}  // namespace rm::weather
