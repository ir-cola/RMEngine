#pragma once
// デカール - 箱に入る三角形を切り出して、デカールの薄いメッシュを作る (docs/DECALS.md)。純粋 - tests/TestDecals.cpp。
//
//   箱       単位立方体 (-0.5 .. 0.5) をワールドへ置く行列 (デカールの大きさ込み)。箱の上 (+Y) から下 (-Y) へ貼る
//   絵       箱を上から見た向き: u = x + 0.5 (右へ)、v = 0.5 - z (絵の上が箱の +Z の側)
//   向き     面の向きと箱の上の向きの角が「薄くなり始める角度」までは濃いまま、「消える角度」で 0。それより横・裏を向いた面
//            には貼らない。濃さは三角形ごとに kFadeBands 段 (段ごとに 1 つの部品: 頂点の色を持たないメッシュでも描ける)
//   浮かせる 切り出した面は面の向きへ `lift` (m) だけ浮かせる (下の面と同じ深さで混ざらない)
//
// 切り出しは「その時そこにあった物」だけ: 後から箱に入ってきた物には貼られない (箱に投影する作り方との違い)。
// 呼ぶ側 (DecalMeshes.h) が、貼った物ごとに切り出し、その物の空間に直して (ToMeshData) 一緒に動かす。

#include "base/Math.h"
#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace rm::decals {

inline constexpr uint32_t kFadeBands = 8;
// 薄くなり始める・消える角度の上限 (度)。90 度 (真横) を超える面には貼らない。
inline constexpr float kMaxFadeAngle = 89.f;

struct DecalBox {
    space3d::Mat4 world;       // 単位立方体 -> ワールド (デカールの大きさ込み)
    float fadeStart = 60.f;    // 度
    float fadeEnd = 80.f;      // 度 (fadeStart 以上にする。違えば fadeStart にそろえる)
    float lift = 0.005f;       // m
};

// 切り出す前に 1 回だけ作る (逆行列と上の向き)。
struct PreparedBox {
    space3d::Mat4 toBox;       // ワールド -> 箱 (-0.5 .. 0.5)
    Vec3 up{0, 1, 0}; // 箱の上の向き (ワールド。長さ 1)
    float cosStart = 0.5f, cosEnd = 0.17f;
    float lift = 0.005f;
    space3d::Bounds bounds;    // 箱を収めるワールドの軸に沿った箱
};
// 平らな箱 (大きさ 0) など逆にできない: nullopt。
std::optional<PreparedBox> Prepare(const DecalBox& box);

// 切り出した物 (ワールドの位置と向き)。三角形は濃さの段ごと (bands[k]: 段 k の三角形の頂点の番号。3 つで 1 つ)。
struct DecalPiece {
    std::vector<space3d::MeshVertex> vertices;
    std::array<std::vector<uint32_t>, kFadeBands> bands;
    size_t Triangles() const;
    bool Empty() const { return Triangles() == 0; }
};

// 面の向き (cos: 面の向きと箱の上の向きの内積) の段。貼らない: nullopt。
std::optional<uint32_t> BandOf(float cosine, float cosStart, float cosEnd);
// 段 k の濃さ (0 < .. <= 1。一番上の段が 1)。
float BandAlpha(uint32_t band);

// メッシュ (自分の空間の `positions` と三角形 `indices`、`normals` は同じ数か空) を `meshToWorld` で置いたものから、
// 箱に入る所を `out` に足す。メッシュの境界 `min` / `max` (自分の空間) が箱に触れなければ何もしない。
// 足した三角形の数を返す。
size_t CutMesh(const PreparedBox& box, std::span<const Vec3> positions, std::span<const Vec3> normals,
               std::span<const uint32_t> indices, const space3d::Mat4& meshToWorld, Vec3 min, Vec3 max, DecalPiece& out);

// 地面 (高さの格子): 箱を上から見た (x, z) の範囲を cells x cells に分けた点 (cells + 1 の 2 乗。行が z)。
struct GroundGrid {
    Vec3 min{0, 0, 0}, max{0, 0, 0};  // x と z だけ使う
    uint32_t cells = 0;                         // 0: 地面を見ない
    // 点 (i, j) のワールドの (x, z)。i が x、j が z の向き。
    Vec2 Point(uint32_t i, uint32_t j) const;
};
// 箱の範囲を、1 マス `step` (m) くらい・多くても `maxCells` に分ける (少なくとも 1)。
GroundGrid GroundGridOf(const PreparedBox& box, float step, uint32_t maxCells);
// 格子の点の地面 (高さ・上向き。無い点は has = 0) から三角形を作って切り出す (2 つの三角形のどちらかの角が無いマスは使わない)。
size_t CutGround(const PreparedBox& box, const GroundGrid& grid, std::span<const float> heights, std::span<const Vec3> normals,
                 std::span<const uint8_t> has, DecalPiece& out);

// 切り出した物を、ワールドから貼った物の空間 (`worldToTarget`。null: ワールドのまま) に直してメッシュにする。段ごとに 1 つの
// 部品 (material = 段の番号。描く側が段の濃さの材質を並べる)。三角形の無い段は部品にしない。
space3d::MeshData ToMeshData(const DecalPiece& piece, const space3d::Mat4* worldToTarget);

// スクリプトで貼る弾の跡の箱: 点 `at` を真ん中に、面の向き `normal` を箱の上にして、その回りに `spin` 度回し、
// 大きさ `size` (x 幅・y 奥行き (面の前後に半分ずつ)・z 縦) にした行列。`normal` が 0: 上向き。
space3d::Mat4 StampMatrix(Vec3 at, Vec3 normal, float spin, Vec3 size);

}  // namespace rm::decals
