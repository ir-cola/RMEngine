#pragma once
// 形の加工 - 平らな多角形を三角形に分ける (穴あり)。斬った切り口のふた (Slice.h) が使う。純粋 - tests/TestMeshEdit.cpp。
//
// 輪は点の並び (最後の点から最初の点へ閉じる。同じ点を最後に繰り返さない)。反時計回り (面積 +) が外の輪、時計回りが穴。
// 穴は、それを含む一番小さい外の輪に入れる (どの外の輪にも入らない穴は捨てる)。外の輪の中の島 (穴の中の外の輪) もよい。
// やり方: 穴を一番近い見える外の点と橋でつなぎ (1 つの輪にする)、耳を切っていく (O(n²))。並んだ点 (一直線) は
// 面積 0 の三角形にして切る (切り口の辺と同じ点を使い続ける: 形が閉じたまま)。

#include "base/Math.h"

#include <cstdint>
#include <span>
#include <vector>

namespace rm::mesh_edit {

// 三角形 (3 つずつ。反時計回り)。番号は、全部の輪の点を順につなげた並びでの位置。
std::vector<uint32_t> TriangulateLoops(std::span<const std::vector<Vec2>> loops);

// 輪の面積 (反時計回りで +)。
float LoopArea(std::span<const Vec2> loop);

}  // namespace rm::mesh_edit
