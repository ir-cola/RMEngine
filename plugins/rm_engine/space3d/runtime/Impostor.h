#pragma once
// 3D - 遠い木の絵 (インポスター。docs/TERRAIN.md 段階 9): モデルを真横の `directions` 方向から撮った絵を横に並べた 1 枚
// (Renderer::BakeImpostor) と、それを板にして描くとき (BundleDraw::board) の決まり。純粋 (BundleVS の板の式と同じ: テスト)。
//
//   撮る向き   k 番目 (0..n-1) は、モデルの空間で角度 θ = k × 2π / n の向き (sin θ, 0, cos θ) の遠くから、Y 軸に向かって真横に
//              (正射影。光は環境光だけ: 色そのものに近い絵。描くときに場面の光を当てる)
//   絵の並び   左から k 番目の四角 (1 辺 kBoardCell ピクセル)。四角の左右はモデルの半径 (原点から x z で一番遠い所) の ±、
//              上下はモデルの下の端 .. 上の端。何も無い所は透明
//   選ぶ四角   置いた向き (yaw: BundlePlace と同じ回し方) とカメラへの水平の向きから、一番近い角度の四角 (BoardCell)
//   板         カメラへ向けて立てる (Y の回りだけ回す)。右 = 上 × 前 (左手系: LookAt と同じ)

#include "base/Math.h"
#include "rm_engine/space3d/runtime/Mesh.h"

#include <cstdint>

namespace rm::space3d {

inline constexpr int kBoardDirections = 8;
inline constexpr uint32_t kBoardCell = 256;

// 板の大きさ (モデルの単位): 半径 (左右は ±radius) と、下と上の端。
struct BoardShape {
    float radius = 0, bottom = 0, top = 0;
};
BoardShape BoardShapeOf(Vec3 min, Vec3 max);
// 撮る k 番目の向き (モデルの空間。長さ 1)。
Vec3 BoardDirection(int k, int directions);
// 置いた向き `yaw` の木を、カメラへの水平の向き (toEyeX, toEyeZ: ワールド。長さは何でもよい) から見るとき使う四角 (0..n-1)。
int BoardCell(float yaw, float toEyeX, float toEyeZ, int directions);
// 板のメッシュ: x -1..1 (左右)、y 0..1 (下から上)、uv は四角 1 つの中 (左上が 0, 0)。材質 0 の部品 1 つ。
MeshData BoardQuad();

}  // namespace rm::space3d
