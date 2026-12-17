#pragma once
// ゲームの AI - ルールの表 (.rmai。docs/GAME_AI.md 3 章)。アニメーションの「ルールの並び」(案 B) と同じ形:
// 「今どの状態で、何をするか」を、上から調べるルールの並びで書く。何体もの敵で使い回す (アセット)。
//
//   値      自分で足す黒板の値 (hp など)。スクリプトの rm::AI(self).SetValue("hp", 0.3f) で入れる
//   状態    名前・動き (待つ / 見回り / 追う / 探す / スクリプトにまかせる)・速さ・動きごとの欄
//   ルール  元 (空: どこでも)・条件 (アニメーションと同じ小さな式。空: いつも)・先
//
// 中身はこの RM_STRUCT をそのまま JSON にしたファイル (憲法 1・9)。条件の式は animation/runtime/Condition (憲法 2)。
// ルールを選ぶ計算は純粋 (シーンも描画も知らない。tests/TestGameAi.cpp)。

#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/animation/runtime/Condition.h"
#include "rm_engine/game_ai/runtime/Perception.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_ai {

inline constexpr char kRulesExtension[] = ".rmai";
inline constexpr char kRulesKind[] = "rm_engine.ai_rules";

RM_ENUM(Label="値の種類")
enum class AiValueType {
    RM_ITEM(Label="数") Number,
    RM_ITEM(Label="真偽") Bool,
};

RM_STRUCT(Label="値")
struct AiValue {
    RM_PROPERTY(Edit, Label="名前", Tooltip="ルールの条件で使う名前 (hp・angry …)。スクリプトはこの名前で値を入れます (rm::AI(self).SetValue)") std::string name;
    RM_PROPERTY(Edit, Label="種類", Tooltip="数: 小数 / 真偽: 0 か 1") AiValueType type = AiValueType::Number;
    RM_PROPERTY(Edit, Label="初めの値", Tooltip="ゲームが始まったときの値 (真偽は 0 / 1)") float value = 0.f;
};

// 状態の動き。(並びは保存に使う: 足すときは後ろに)
RM_ENUM(Label="動き")
enum class AiAction {
    RM_ITEM(Label="待つ") Wait,
    RM_ITEM(Label="見回り") Patrol,
    RM_ITEM(Label="追う") Chase,
    RM_ITEM(Label="探す") Search,
    RM_ITEM(Label="スクリプトにまかせる") Script,
    RM_ITEM(Label="攻撃") Attack,
    RM_ITEM(Label="逃げる") Flee,
};

RM_STRUCT(Label="AI の状態")
struct AiState {
    RM_PROPERTY(Edit, Label="名前", Tooltip="ルールの「元」「先」で使う名前 (見回り・追う …)。スクリプトの rm::AI(self).State() もこの名前") std::string name;
    RM_PROPERTY(Edit, Label="動き",
                Tooltip="待つ: その場で止まる / 見回り: 部品「AI」の「見回る道」の点を順に (道が無ければ、始めにいた所のまわりをうろうろ) / 追う: 相手 (見えなければ最後に分かった所) へ / 探す: 最後に分かった所へ行き、まわりを見回す / スクリプトにまかせる: AI は動かさない (ナビもスクリプトが) / 攻撃: 届く距離まで近づき、相手を向いて止まり、間の秒ごとに合図 (スクリプトへ AIAttack・アニメーターへトリガー) / 逃げる: 相手から離れる距離まで離れる")
    AiAction action = AiAction::Wait;
    RM_PROPERTY(Edit, Label="速さ", Tooltip="ナビの動く者の速さ (1 秒に進む長さ)。0: 部品「ナビの動く者」の速さのまま", Min=0, Max=1000, Step=0.1) float speed = 0.f;
    RM_PROPERTY(Edit, Label="見回す半径", Tooltip="探す: 最後に分かった所のまわりの、この半径の中の点を見て回る", Min=0, Max=1000, Step=0.1, ShowIf="action=Search")
    float searchRadius = 4.f;
    RM_PROPERTY(Edit, Label="見回す点の数", Tooltip="探す: 最後に分かった所に着いてから、まわりの点をいくつ回るか (回り終えると「着いた」が 1)", Min=0, Max=100, ShowIf="action=Search")
    int searchPoints = 3;
    RM_PROPERTY(Edit, Label="届く距離", Tooltip="攻撃: 相手がこの距離の中で見えていると、止まって相手を向き、合図を送ります。遠い・見えないときは近づきます (「着いた」は届いている間 1)", Min=0, Max=100000, Step=0.1, ShowIf="action=Attack")
    float attackRange = 2.f;
    RM_PROPERTY(Edit, Label="間の秒", Tooltip="攻撃: 合図を送る間 (秒)。届いたらすぐ 1 回目", Min=0, Max=3600, Step=0.1, ShowIf="action=Attack")
    float attackInterval = 1.2f;
    RM_PROPERTY(Edit, Label="アニメのトリガー", Tooltip="攻撃: 合図のときに、同じ物の部品「アニメーター」の状態とルールのこのトリガーを入れます (空: 入れない)。スクリプトにはいつも OnEvent(\"AIAttack\") が届きます", ShowIf="action=Attack")
    std::string attackTrigger = "attack";
    RM_PROPERTY(Edit, Label="離れる距離", Tooltip="逃げる: 相手 (分かっている所) から、この距離まで離れます (離れている間「着いた」が 1)", Min=0, Max=100000, Step=0.5, ShowIf="action=Flee")
    float fleeDistance = 10.f;
};

RM_STRUCT(Label="AI のルール")
struct AiRule {
    RM_PROPERTY(Edit, Label="元", Tooltip="今この状態のときだけ調べる (状態の名前)。空: どこでも") std::string from;
    RM_PROPERTY(Edit, Label="条件",
                Tooltip="真のとき移る。アニメーションのルールと同じ書き方: 見えている / 距離 < 3 / !気づいている && 時間 > 4 / hp <= 0。決まった名前: 見えている・聞こえた・気づいている・知らされた・相手がいる・距離・見失って・時間・着いた (英語でも)。空: いつも")
    std::string condition;
    RM_PROPERTY(Edit, Label="先", Tooltip="移る先の状態の名前") std::string to;
};

RM_STRUCT(Label="AI (状態とルール)")
struct AiRules {
    RM_PROPERTY() std::string kind = kRulesKind;  // ファイルの種類 (インスペクターには出ない)
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Edit, Label="値", Tooltip="ルールの条件で使う、自分で足す値 (決まった名前のほかに)。スクリプトが入れます") std::vector<AiValue> values;
    RM_PROPERTY(Edit, Label="状態", Tooltip="最初の状態 (空: 一番上) から始まります") std::vector<AiState> states;
    RM_PROPERTY(Edit, Label="ルール", Tooltip="毎刻み上から調べて、元が合って条件が真の最初の 1 行で移ります。上ほど強い") std::vector<AiRule> rules;
    RM_PROPERTY(Edit, Label="最初の状態", Tooltip="Play の始めの状態の名前。空: 状態の一番上") std::string initial;
};

// ファイルの中身 (JSON) を読む。読めない・種類が違う: nullopt (`error` に理由)。`unknowns`: 知らないキー (書き戻す)。
std::optional<AiRules> ReadAiRules(std::string_view bytes, std::string* error = nullptr, reflect::Unknowns* unknowns = nullptr);
// ファイルの中身 (JSON)。知らないキー `unknowns` を書き戻す (憲法 6)。
std::string WriteAiRules(const AiRules& r, const reflect::Unknowns* unknowns = nullptr);

// 新しい .rmai の見本 (見回り → 見えたら追う → 見失ったら探す → 探し終えたら見回り)。
AiRules SampleAiRules();

// 読み込んだときに 1 回、名前を番号にし、式を解いたもの。
struct CompiledAiRule {
    int from = -1;  // 元の状態 (-1: どこでも)
    int to = -1;    // 先の状態 (-1: 無い状態の名前 - 当たらない)
    animation::Condition condition;
    std::string problem;  // 当たらない理由・知らない名前 (空: 無し)
    bool broken = false;  // 当たらない (式の間違い・無い状態)
};
struct CompiledAiRules {
    std::vector<AiValue> values;
    std::vector<AiState> states;
    std::vector<CompiledAiRule> rules;
    int initial = 0;  // 最初の状態 (状態が無い: -1)
    int FindState(std::string_view name) const;
};
CompiledAiRules CompileAiRules(const AiRules& r);

// 行ごとの調べた結果 (タブで光らせる・理由を出す)。
enum class AiRuleCheck {
    NotHere,  // 元が今の状態ではない
    False,    // 条件が偽
    Chosen,   // これで決まった
    Below,    // 上の行で決まったので調べていない
    Broken,   // 当たらない (式の間違い・無い状態)
};

// 黒板に .rmai の値を入れる (まだ無い名前だけ。スクリプトが先に入れた値は残す)。
void SeedValues(Board& b, const CompiledAiRules& r);

// 1 刻み: 上から調べ、元が合って条件が真の最初の行。`self`: 自分の位置 (距離)。
// 返す: 移る先の状態 (-1: 移らない。当たった行の先が今の状態と同じときも -1)。`rule`: 当たった行 (-1: 無し)。
// `checks`: 行ごとの結果 (null: 要らない)。状態を変えるのは呼ぶ側 (EnterState)。
int StepAiRules(const CompiledAiRules& r, const Board& b, Vec3 self, int* rule = nullptr, std::vector<AiRuleCheck>* checks = nullptr);

// 状態に入る (時間と「着いた」を 0 に)。
void EnterState(Board& b, int state);

// 見回りの次の点: 輪 (`closed`) は回り、線は端で引き返す (`dir` は +1 / -1。呼ぶ側が持つ)。点が 1 つ以下: 0。
int NextPatrolPoint(int count, int current, int& dir, bool closed);
// うろうろ・探すの点を選ぶ種 (エンティティと何回目かから。リプレイで同じ点)。
uint32_t WanderSeed(int entity, uint32_t count);

// 攻撃 (A3): 合図を送る番か。`clock` は次の合図までの秒 (状態に入ったら 0: 届いたらすぐ)。届いていない間も時間は進む。
bool AttackDue(float& clock, float interval, float dt, bool inRange);
// 逃げる (A3): 相手 `threat` から自分 `self` の向きへ、相手から `distance` の所。3D は高さを見ない (自分の高さ)・
// 2D (`flat`) は平面。自分が相手と同じ所: `fallback` の向き (長さは問わない。0: +X)。
Vec3 FleePoint(Vec3 self, Vec3 threat, float distance, bool flat, Vec3 fallback);

}  // namespace rm::game_ai
