#pragma once
// デカール - スクリプトで一時的に貼った物 (弾の跡。rm::Decals::Stamp)。見本の部品「デカール」が持ち (RM_TRANSIENT: 保存しない)、
// 数の上限を超えると古い物から消える。時間はシステム (Register.cpp の「デカール」) が進め、消えるまでの秒を過ぎた物を消す。
// 切り出し (StampCut) は最初に見た描き手が 1 回だけ作り、ほかの描き手 (ゲームビューと Play 中のシーンビュー) も同じ物を使う:
// 貼った時にそこにあった物に貼り付き、その物が動くと一緒に動く。純粋 - tests/TestDecals.cpp。

#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace rm::decals {

// 1 つの弾の跡の切り出し: 貼った物ごとのメッシュ (その物の空間。entity 0: 地面 - ワールドのまま)。
struct StampCut {
    struct Piece {
        int entity = 0;
        space3d::MeshData mesh;
    };
    std::vector<Piece> pieces;
};

struct DecalStamp {
    uint64_t serial = 0;           // 描き手が GPU に上げた物を覚える鍵 (この組の中で 2 度出ない)
    space3d::Mat4 box;             // 単位立方体 -> ワールド
    float age = 0;                 // 貼ってからの秒
    std::shared_ptr<const StampCut> cut;  // null: まだ切り出していない
};

struct DecalStamps {
    std::deque<DecalStamp> list;  // 古い順
    uint64_t next = 1;
};

// 残す数の上限 (部品の欄の範囲と同じ)。
inline constexpr int kMaxStamps = 10000;

// 貼る: 一番新しい物として足し、`keep` (1..kMaxStamps) を超えた分を古い物から消す。足した物の serial を返す。
uint64_t AddStamp(DecalStamps& stamps, const space3d::Mat4& box, int keep);
// `dt` 秒進める。`life` > 0 のとき、その秒を過ぎた物を消す。
void AgeStamps(DecalStamps& stamps, float dt, float life);
// 消えていく濃さ (1: そのまま .. 0: 消えた)。`life` <= 0: いつも 1。最後の `fadeOut` 秒で 1 から 0 へ。
float StampAlpha(float age, float life, float fadeOut);

}  // namespace rm::decals
