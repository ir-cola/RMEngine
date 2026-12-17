#pragma once
// 3D 空間 (エディター) - 形の三角形を減らす (自動の LOD: docs/LOD.md 2-a)。計算は meshoptimizer (src/third_party/meshoptimizer。MIT)
// の辺をつぶす簡略化 (quadric)。純粋: tests/TestMeshLod.cpp でテストする。
// エディターだけ: 作った段は書き出しで .rmmesh の LODS に焼くので、ゲームは meshoptimizer を使わない。
// 後でモデリングのソフトの「減らす」もこれを使う (同じ式を 2 か所に書かない)。
//
// 守る物: 部品 (材質) の境目 (部品が 2 つ以上のとき、部品の縁は動かさない: 材質の間に隙間が開かない)・UV と法線の切れ目
// (同じ位置の別の頂点は縫い目として meshoptimizer が守る)・骨の重みとブレンドシェイプ (頂点は増やさず、残った頂点を指す)。

#include "rm_engine/space3d/runtime/MeshLod.h"

namespace rm::space3d {

// 段 0 (mesh.indices / parts) の三角形を、部品ごとに `ratio` (0..1) の割合まで減らした段 1 つ (screenSize は 0)。
// `from`: 減らし始める並び (前の段。null: 段 0)。部品の三角形がもう目標以下ならそのまま写す。
MeshLod SimplifyMesh(const MeshData& mesh, float ratio, const MeshLod* from = nullptr);

// 取り込みの設定で段を作る (mesh.lods)。
//   - 設定で切っている: 段を消す (自分で作った段 `_LOD1` も使わない)
//   - 自分で作った段がもうある (リーダーが `_LOD1` … を読んだ): 作らず、画面の大きさだけ設定のものにする
//   - 三角形が kLodMinTriangles より少ない: 作らない
//   - 前の段より 15 % も減らない段は作らない (減らせない形: それより粗い段も作らない)
void MakeLods(MeshData& mesh, const LodOptions& o);

}  // namespace rm::space3d
