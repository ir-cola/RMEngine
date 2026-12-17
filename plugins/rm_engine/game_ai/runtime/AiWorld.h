#pragma once
// ゲームの AI - Play の間の AI の世界 (シーンが持つ: Scene::PlayState)。システム「AI」(固定の刻み・ナビの前) が毎刻み:
//   1 部品「目と耳」の物を集める (新しい AI に黒板を作る・部品が無くなった物の黒板を捨てる)
//   2 見る番の AI は、気づくタグの物を見る (距離 → 角度 → 物理の光線で隠れるか)。届いた音を聞く。黒板を進める
//   3 気づいた / 忘れたら、その AI のスクリプトへ OnEvent("AINoticed") / OnEvent("AILost")
//   4 部品「AI」の物は、ルール (.rmai) を上から調べて状態を決め (移ったら OnEvent("AIState"))、状態の動きをする (AiMove.h)
//   群れ (A3): 初めて相手を見つけた AI は、知らせ方で仲間に知らせる (次の刻みの始めに届く) / 声を出す (次の刻みに聞く)
//   攻撃 (A3): 合図ごとに OnEvent("AIAttack") と、口 kAttackSignalPoint (AiPorts.h: アニメーターのトリガー)
// 設計 docs/GAME_AI.md 4 章。計算は Perception.h と AiRules.h (純粋)。

#include "rm_engine/game_ai/runtime/AiMove.h"
#include "rm_engine/game_ai/runtime/AiRules.h"
#include "rm_engine/game_ai/runtime/Components.h"
#include "rm_engine/game_ai/runtime/Perception.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rm::game_ai {

// スクリプトへのイベントの名前。
inline constexpr char kNoticedEvent[] = "AINoticed";  // 気づいた (e.entity = 相手 (いない: 無効)・e.text = "sight" / "hearing" / "alert")
inline constexpr char kLostEvent[] = "AILost";        // 忘れた (覚えている時間を過ぎた)
inline constexpr char kStateEvent[] = "AIState";      // 状態が変わった (e.text = 新しい状態の名前・e.number = その番号・e.entity = 相手)
inline constexpr char kAttackEvent[] = "AIAttack";    // 攻撃の合図 (e.entity = 相手・e.number = この状態で何回目か・e.text = 状態の名前)

// 物の目の所と前 (ワールド)。2D の物は平面の (x, y, 0)。
struct Eye {
    Vec3 position{0, 0, 0};  // 足元 (物の位置)
    Vec3 eye{0, 0, 0};       // 目
    Vec3 forward{0, 0, 1};   // 前 (長さ 1)
    Vec3 up{0, 1, 0};        // 扇を回す軸 (3D: 上 / 2D: 奥)
    bool flat = false;       // 2D
    bool side = false;       // 横から見る 2D (目の高さを上へ足す・前は左右だけ)
};

// 物の目 (`facing`: 2D の動いた向きを覚えている物。無い: 回転から)。物が無い・位置を持たない: false。
bool EyeOf(const game_production::Scene& scene, int entity, const AiSenses& s, const Vec3* facing, Eye& out);
// 物の位置 (ワールド。2D は (x, y, 0))。持たない: false。
bool PositionOf(const game_production::Scene& scene, int entity, Vec3& out);

class AiWorld {
public:
    struct Agent {
        Board board;
        float clock = 0;          // 次に見る番までの秒
        Vec3 lastPosition{0, 0, 0};
        bool placed = false;      // lastPosition がある
        Vec3 facing{0, 0, 0};     // 2D の動いた向き (0: まだ動いていない)
        Eye eye;                  // 最後の刻みの目 (シーンビューの線)
        bool everNoticed = false; // (ログは初めて気づいたときだけ)
        // 部品「AI」の物 (A2): ルールと動き。
        std::string rulesId;                           // 読んだ .rmai (部品のものが変わったら読み直す)
        bool rulesFailed = false;
        std::shared_ptr<const CompiledAiRules> rules;  // 読んだルール (無い・読めない: null)
        int rule = -1;                                 // 最後の刻みに当たった行 (-1: 無し)
        std::vector<AiRuleCheck> checks;               // 行ごとの結果 (タブ「AI」)
        int forced = -1;                               // スクリプトの SetState (次の刻みの始めに移る)
        bool toldState = false;                        // (ログは初めて状態が変わったときだけ)
        Motion motion;
        // 群れ (A3): 部品「目と耳」のチームと知らせる距離 (最後の刻みのもの。スクリプトの Alert が使う)。
        std::string team;
        float alertRange = 0;
        bool toldCall = false, toldAttack = false;     // (ログは初めてのときだけ)
    };
    struct Noise {
        Vec3 at{0, 0, 0};
        float loudness = 1.f;
        int maker = 0;
    };

    void Step(game_production::SystemContext& ctx);
    // 音を出す (次の刻みに聞く)。2D の音は (x, y, 0)。
    void MakeNoise(Vec3 at, float loudness, int maker);
    // スクリプト: ルールを待たずに名前の状態へ (次の刻みに移る)。無い状態・ルールの無い AI: false。
    bool SetState(int entity, std::string_view name);
    // 仲間に知らせる (A3。次の刻みの始めに、`from` の「知らせる距離」の中の同じチームの AI へ)。`from` が目と耳の AI でない: false。
    bool Alert(int from, int target, Vec3 at);

    Agent* Find(int entity);
    const Agent* Find(int entity) const;
    const std::unordered_map<int, Agent>& Agents() const { return agents_; }
    // 最後の刻みに聞いた音 (シーンビューの線)。
    const std::vector<Noise>& RecentNoises() const { return recent_; }

private:
    // 部品「AI」の 1 刻み: ルールを読み、状態を決め、動く。
    void Think(game_production::SystemContext& ctx, game_production::SceneEntity& e, const AiBrain& brain, Agent& a);

    std::unordered_map<int, Agent> agents_;
    std::vector<Noise> noises_;   // まだ聞いていない音
    std::vector<Noise> recent_;   // 最後の刻みに聞いた音
    struct Call {
        int from = 0, target = 0;
        Vec3 at{0, 0, 0};
    };
    std::vector<Call> calls_;     // まだ届けていない知らせ
    uint64_t steps_ = 0;
};

// 再生中のシーンの AI の世界 (最初に呼んだときに作る) / あれば (作らない)。
AiWorld& AiWorldOf(game_production::Scene& scene);
AiWorld* FindAiWorld(game_production::Scene& scene);
const AiWorld* FindAiWorld(const game_production::Scene& scene);

// システム「AI」。
void RunAi(game_production::SystemContext& ctx);

}  // namespace rm::game_ai
