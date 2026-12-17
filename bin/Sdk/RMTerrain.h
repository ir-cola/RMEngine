// RMTerrain.h - スクリプト用の地形 (プラグイン ゲーム制作 × 地形が提供する)。
//
//   #include "RMTerrain.h"
//   float h;  rm::Vec3 n;
//   if (rm::Terrain::GroundAt(pos, &h, &n)) { ... }   // 地面の高さ (ワールドの Y) と向き。地形の外・穴: false
//   float y = rm::Terrain::HeightAt(pos);               // 地面の高さ (地面が無い所は 0。確かめるときは GroundAt)
//   std::string layer = rm::Terrain::LayerAt(pos);     // 一番濃い層の名前 (足音・砂ぼこり)。地面が無い: 空
//   float grass = rm::Terrain::LayerWeight(pos, "草地"); // その層の濃さ 0..1 (地面が無い・無い名前: 0)
//   rm::Terrain::Lower(pos, 3.f, 1.5f);                 // 半径 3 m を 真ん中で 1.5 m 下げる (爆発の穴・掘る)
//   rm::Terrain::Raise(pos, 5.f, 2.f);                  // 上げる。Smooth (ならす)・Flatten (平らに)・Dig / Fill (穴) も
//   rm::Terrain::SetGrassDistance(400.f);               // 草を描く距離 (m)。見せ場だけ遠くまで生やす・遅い PC では近くだけに
//
// 地面は、シーンに置いた地形 (有効な部品「地形」) の三角形 (描く三角形・物理の当たりと同じ)。いくつもの地形が重なる所は
// 一番高い地面 (層もその地形のもの)。pos は x と z を使う。層の濃さは描く絵と同じ混ぜ方 (まわりの 4 点から線形に)。
// 使い道: 物を地面に置く・NPC を地面に沿わせる・足音や砂ぼこりを層で変える。爆発で地面をえぐる・道を平らにする。
// 地形を変えるのは Play の間だけ (Play を止める・シーンを切り替えると元に戻る。ファイルには書かない)。式はエディターの筆と
// 同じ (縁はなめらかに薄く)。物理の当たり・描く形・ナビ (焼き直すまでは前のまま) は変わった区画から作り直す。
// 光線で調べるときは物理の rm::Physics::Raycast (RMPhysics.h) がそのまま地形に当たる。
// プラグイン ゲーム制作 × 地形がない (2D のゲーム) と、どれも地面なしを返す。
#pragma once

#include "RM.h"
#include "RMTerrainAbi.h"

#include <string>

namespace rm {

namespace Terrain {
namespace detail {
inline const RmTerrainApi* Api() { return Part<RmTerrainApi>(RM_PART_TERRAIN, RM_PART_TERRAIN_VERSION); }
}  // namespace detail

// `pos` の真下 (と真上) の地面。あれば true と、`height` (ワールドの Y)・`normal` (面の上向き)。どちらも null でよい。
inline bool GroundAt(Vec3 pos, float* height, Vec3* normal = nullptr) {
    const float at[3] = {pos.x, pos.y, pos.z};
    float h = 0, n[3] = {0, 1, 0};
    const RmTerrainApi* a = detail::Api();
    if (!a || !a->groundAt(rm::Api()->ctx, at, &h, n)) return false;
    if (height) *height = h;
    if (normal) *normal = {n[0], n[1], n[2]};
    return true;
}
// 地面の高さ (ワールドの Y)。地面の無い所は 0。
inline float HeightAt(Vec3 pos) {
    float h = 0;
    return GroundAt(pos, &h) ? h : 0.f;
}
// `pos` の地面の一番濃い層の名前。地面が無い: 空。
inline std::string LayerAt(Vec3 pos) {
    const float at[3] = {pos.x, pos.y, pos.z};
    const RmTerrainApi* a = detail::Api();
    if (!a) return {};
    char small[128];
    const int n = a->layerAt(rm::Api()->ctx, at, small, sizeof(small));
    if (n < 0) return {};
    if (static_cast<size_t>(n) < sizeof(small)) return std::string(small, static_cast<size_t>(n));
    std::string big(static_cast<size_t>(n) + 1, '\0');  // (長い名前: もう一度)
    a->layerAt(rm::Api()->ctx, at, big.data(), static_cast<uint32_t>(big.size()));
    big.resize(static_cast<size_t>(n));
    return big;
}
// `pos` の地面の、名前 `name` の層の濃さ (0..1)。地面が無い・その名前の層が無い: 0。
inline float LayerWeight(Vec3 pos, const std::string& name) {
    const float at[3] = {pos.x, pos.y, pos.z};
    const RmTerrainApi* a = detail::Api();
    return a ? a->layerWeight(rm::Api()->ctx, at, name.c_str()) : 0.f;
}
// --- 地形を変える (版 3)。何か変わった: true。地形が無い・何も変わらない (範囲の外・高さの範囲の端): false。 ---
namespace detail {
inline bool Shape(int tool, Vec3 pos, float radius, float amount, float height) {
    const float at[3] = {pos.x, pos.y, pos.z};
    const RmTerrainApi* a = Api();
    return a && a->shape(rm::Api()->ctx, tool, at, radius, amount, height) != 0;
}
}  // namespace detail
// `pos` を真ん中に半径 `radius` m を、真ん中で `meters` m 上げる (縁ほど少なく)。
inline bool Raise(Vec3 pos, float radius, float meters) { return detail::Shape(0, pos, radius, meters, 0); }
// ... 下げる。
inline bool Lower(Vec3 pos, float radius, float meters) { return detail::Shape(1, pos, radius, meters, 0); }
// まわりの高さの平均へ寄せる (`strength` 0..1)。
inline bool Smooth(Vec3 pos, float radius, float strength = 1.f) { return detail::Shape(2, pos, radius, strength, 0); }
// 高さ `height` (ワールドの Y) へ寄せる (`strength` 0..1。1: 真ん中はその高さに)。
inline bool Flatten(Vec3 pos, float radius, float height, float strength = 1.f) { return detail::Shape(3, pos, radius, strength, height); }
// 穴を開ける (筆の内側半分の点)。地面が無くなり、物は落ちる。
inline bool Dig(Vec3 pos, float radius) { return detail::Shape(4, pos, radius, 1, 0); }
// 穴を埋める。
inline bool Fill(Vec3 pos, float radius) { return detail::Shape(5, pos, radius, 1, 0); }
// --- 草を描く距離 (版 4。部品「地形」の「草を描く距離」。Play の間だけ)。 ---
// 全部の地形の草を描く距離を `meters` m に。地形が無い: false。
inline bool SetGrassDistance(float meters) {
    const RmTerrainApi* a = detail::Api();
    return a && a->grassDistance(rm::Api()->ctx, meters < 0 ? 0 : meters) >= 0;
}
// 今の草を描く距離 (m)。地形が無い: 0。
inline float GrassDistance() {
    const RmTerrainApi* a = detail::Api();
    const float m = a ? a->grassDistance(rm::Api()->ctx, -1.f) : 0.f;
    return m > 0 ? m : 0.f;
}
}  // namespace Terrain

}  // namespace rm
