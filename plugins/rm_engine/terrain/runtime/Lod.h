#pragma once
// 地形 - 遠くを粗くする (LOD。docs/TERRAIN.md 5-2・段階 5)。区画ごとに、細かさの段 (ChunkMesh.h の 0..kLodLevels - 1) を
// カメラから選ぶ。
//
//   ずれ   段 L で粗くしたときに一番ずれる高さ (m)。区画の点ごとに「段 L の三角形の上の高さ」との差の一番大きいもの
//          (粗い段ほど大きい: 前の段より小さくならないようにそろえる)
//   選び方 そのずれが画面で何ピクセルになるか (透視: ずれ x 画面の縦の半分 x 投影の [1][1] / カメラから区画の箱までの
//          距離。平行投影: ずれ x 画面の縦の半分 x 投影の [1][1]) を出し、部品の「細かさ」(既定 2 px) 以下の一番粗い段
//   穴     穴のある区画はいつも段 0 (粗い三角形 1 つが穴をまたぐと、穴が段の大きさまで広がって見えるため)
//   スカート となりの区画と段が違うと、共有する縁の線が食い違う。縁の点は 2 つの区画で同じなので、すき間は「縁の点と
//          段 L の縁の線との差」の 2 倍より小さい。その深さ (と少しの余り) の帯を縁から垂らして隠す
// 純粋 - tests/TestTerrainLod.cpp でテストする (近い区画ほど細かい・選んだ段のずれが上限より小さい・穴・スカートの深さ)。

#include "base/Math.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <array>

namespace rm::terrain {

// 区画 1 つの細かさの測り (区画の中身とまわりの点で決まる: 作り直すのは ChunkMeshKey が変わったとき)。
struct ChunkLod {
    std::array<float, kLodLevels> error{};  // 段ごとのずれ (m。段 0 は 0)
    float low = 0, high = 0;                // 区画の点 (縁も) の一番低い・高い高さ (m)
    float skirt = 0;                        // 縁から垂らす帯の深さ (m)
    bool holes = false;                     // 区画の点 (縁も) に穴がある
};
ChunkLod MeasureChunk(const TerrainData& t, int cx, int cz);

// 選ぶときのカメラ。
struct LodView {
    Vec3 eye;                    // カメラの場所 (ワールド)
    bool orthographic = false;
    float pixelsPerMeter = 0;    // 透視: 1 m 先の 1 m が何ピクセルか。平行投影: 1 m が何ピクセルか。0: 分からない (いつも段 0)
    float detail = 2.f;          // 許すずれ (ピクセル)
};
// カメラの行列と絵の縦のピクセル数から。`viewHeight` <= 0: 分からない (いつも段 0)。
LodView MakeLodView(const space3d::Mat4& view, const space3d::Mat4& projection, float viewHeight, float detail);
// 区画 (ワールドの箱 boxMin..boxMax) の段。
int ChooseLevel(const ChunkLod& lod, Vec3 boxMin, Vec3 boxMax, const LodView& v);

}  // namespace rm::terrain
