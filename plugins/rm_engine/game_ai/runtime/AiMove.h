#pragma once
// ゲームの AI - 状態の動き (docs/GAME_AI.md 3 章・4 章の 5)。動かすのはナビ: ここは「ナビの動く者」(3D・上から見る 2D)・
// 「横の動く者」・「マス目の動く者」の行き先と速さを決めるだけ (歩く・よける・向くはナビ)。
//
//   待つ                入ったときに止める。「着いた」は 1
//   見回り              部品「AI」の「見回る道」(部品「道」の物) の点を順に。線の道は端で引き返し、輪と円は回る。
//                       点の「止まる (秒)」だけ待つ。道が無ければ、始めにいた所のまわりの「うろうろの半径」の中の
//                       ナビの点へ (着いたら「うろうろの待ち」秒待って次)
//   追う                相手 (見えていれば今の位置・見失えば最後に分かった所) へ。相手が少し動いたら行き先を直す
//   探す                最後に分かった所へ行き、着いたら「見回す半径」の中の点を「見回す点の数」だけ回る。回り終えると「着いた」
//   スクリプトにまかせる 何もしない (ナビもスクリプトが動かす)
//   攻撃 (A3)           相手が「届く距離」の中で見えていれば止まり (向くのは呼ぶ側)、「間の秒」ごとに合図 (返り値)。
//                       届かない・見えないときは、追うと同じに近づく。動く者が無い物 (砲台) は、その場で
//   逃げる (A3)         相手 (分かっている所) から「離れる距離」の所へ。離れたら止まって「着いた」

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_ai/runtime/AiRules.h"
#include "rm_engine/game_ai/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <cstdint>
#include <string>
#include <vector>

namespace rm::game_ai {

// 動きの続き (AI ごとに Play の間だけ持つ)。
struct Motion {
    int state = -1;            // この動きの状態 (変わったら始めから)
    bool going = false;        // 行き先を頼んだ
    Vec3 goal{0, 0, 0};        // 頼んだ行き先 (ワールド。2D は (x, y, 0))
    float goingTime = 0;       // 頼んでからの秒 (着かないまま長いときは次へ)
    float wait = 0;            // 着いて待つ残りの秒 (-1: 待っていない)
    int point = -1;            // 見回りの点
    int dir = 1;               // 見回りの向き (線の道)
    uint32_t picks = 0;        // でたらめな点を選んだ回数 (種)
    int searchLeft = 0;        // 探す: 残りの見回す点
    bool searchAround = false; // 探す: 最後に分かった所に着いた
    Vec3 searchCenter{0, 0, 0};
    Vec3 home{0, 0, 0};        // 始めにいた所 (うろうろの真ん中)
    bool homeSet = false;
    bool halted = false;       // ナビに止まってもらった (次に歩くときに続けてもらう)
    float attackClock = 0;     // 攻撃: 次の合図までの秒
    int attacks = 0;           // 攻撃: この状態で送った合図の数
    Vec3 fleeFrom{0, 0, 0};    // 逃げる: 行き先を決めたときの相手の所
    bool warnedMover = false, warnedPath = false;
};

// 動く者の種類 (ナビのどの部品か)。
enum class MoverKind { None, Agent, Side, Grid };
MoverKind MoverOf(const game_production::SceneEntity& e);

// 状態の動きを 1 刻み。`self`: 物の今の位置。`board.arrived` を書く。返す: 攻撃の合図を送った (この刻み)。
bool Act(game_production::Scene& scene, const RuntimeRegistry* registry, game_production::SceneEntity& e, Vec3 self, const AiBrain& brain,
         const AiState& state, Board& board, Motion& m, float dt);

// 見回りの道の点 (ワールド) と、それぞれの待つ秒。道が使えない: false (`closed`: 輪か円)。
bool PatrolPoints(game_production::Scene& scene, const RuntimeRegistry* registry, int pathEntity, std::vector<Vec3>& points, std::vector<float>& waits,
                  bool& closed);

}  // namespace rm::game_ai
