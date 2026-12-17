#pragma once
// ゲームの AI - 気づく計算 (視界・音・覚えている時間・黒板の値。docs/GAME_AI.md 2・4 章)。純粋: シーンも物理も描画も
// 知らない (光線で隠れるかは、呼ぶ側が答えを渡す)。3D も 2D も同じ式 (2D は z = 0 の点と向き)。
// tests/TestGameAi.cpp でテストする。

#include "base/Math.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_ai {

// 「まだ無い」の秒と距離 (条件の式で比べやすい大きな数。見たことがない相手の `見失って`・覚えていない相手の `距離`)。
inline constexpr float kNever = 1e9f;

// --- 視界 ------------------------------------------------------------------------------------------------
// `point` が目 `eye` から見て、`forward` の向きの視界 (全体で `angleDegrees` 度・`range` まで) の中か。隠れるかは見ない。
// 角度 360 以上: まわり全部。`forward` が 0: 前が無いので、距離だけで見る。
bool InSight(Vec3 eye, Vec3 forward, Vec3 point, float range, float angleDegrees);

// 視界の扇の縁 (線に描く点。目から見て、左の縁 → 右の縁の順に `segments` + 1 点・半径 `range`)。`up` のまわりに回す
// (3D: ワールドの上 / 2D: 奥 (0, 0, 1))。角度 360 以上: 円。
std::vector<Vec3> SightArc(Vec3 eye, Vec3 forward, Vec3 up, float range, float angleDegrees, int segments);

// --- 音 --------------------------------------------------------------------------------------------------
// 大きさ `loudness` (1 = ふつう) の音が、聞こえる距離 `hearing` の耳に届くか (壁は見ない: Unreal の聴覚と同じ)。
bool Hears(Vec3 ear, Vec3 noise, float hearing, float loudness);

// --- 黒板 ------------------------------------------------------------------------------------------------
// 部品「目と耳」の値のうち、覚える計算に使うもの。
struct SenseParams {
    float memory = 5.f;  // 覚えている時間 (秒)
};

// 1 刻みに気づいたこと (呼ぶ側が集める)。
struct SenseInput {
    // 見る番だったか (false: 見ていない刻み = 前の「見えている」のまま。光線は撃たない)。
    bool checked = false;
    // 見えた相手 (見る番のとき。いない: 0) とその位置。
    int seen = 0;
    Vec3 seenAt{0, 0, 0};
    // 今の相手の位置 (相手が今もいる: 見えている間はこれで「最後に見た所」を更新する)。nullopt: いない (消えた)。
    std::optional<Vec3> targetNow;
    // 聞いた音 (この刻みに届いた物の一番大きい物)。`maker` が気づくタグの物なら、相手にしてよい。
    bool heard = false;
    Vec3 heardAt{0, 0, 0};
    int heardMaker = 0;  // 気づくタグの物が鳴らした音: その物。ほか: 0
};

// 黒板 (AI ごと。Play の間だけ)。
struct Board {
    int target = 0;           // 気づいた相手 (0: いない)
    bool seen = false;        // 今見えている
    Vec3 known{0, 0, 0};      // 相手の分かっている所 (見えている: 今の位置 / 見失った: 最後に見た所 / 聞いた: 音の所)
    float sinceSeen = kNever;     // 最後に見てから (見えている間 0)
    float sinceHeard = kNever;    // 最後に聞いてから
    float sinceAlerted = kNever;  // 仲間に知らされてから (A3)
    Vec3 heardAt{0, 0, 0};
    Vec3 alertedAt{0, 0, 0};
    bool heard = false;       // 覚えている時間の中に聞いた
    bool alerted = false;     // 覚えている時間の中に知らされた
    bool aware = false;       // 気づいている (見えている・覚えている間)
    // ルールの値 (A2): 今の状態と、その中の秒・行き先に着いた。
    int state = -1;
    float stateTime = 0;
    bool arrived = false;
    // 自分で足した値 (名前と値。スクリプトの SetValue と .rmai の「値」)。
    std::vector<std::pair<std::string, float>> values;
};

// 何が変わったか (スクリプトへのイベント: AINoticed / AILost)。
struct BoardChange {
    bool noticed = false;  // 気づいていなかった → 気づいた
    bool lost = false;     // 気づいていた → 忘れた
    bool sawNow = false;   // 見えていなかった → 見えた
};

// 1 刻み (`dt` 秒) 進める: 時間を足し、気づいたことを書き、覚えている時間を過ぎたら忘れる。
BoardChange StepBoard(Board& b, const SenseInput& in, const SenseParams& p, float dt);

// 仲間に知らされた (A3。`target`: 相手 (分からない: 0)・`at`: その所)。「気づいている」になるのは次の StepBoard
// (気づいていなかった AI には、そこで「気づいた」が出る)。
void Alert(Board& b, int target, Vec3 at);

// --- 群れ (A3) --------------------------------------------------------------------------------------------
// 知らせを受けられる AI (部品「目と耳」の物)。
struct Mate {
    int entity = 0;
    std::string_view team;
    Vec3 at{0, 0, 0};
    bool flat = false;
};
// `self` が `from` から知らせるとき、受ける仲間: 自分でない・同じチーム (空のチームは仲間がいない)・同じ空間 (2D / 3D)・
// `range` の中。並びは `mates` の順。
std::vector<int> AlertReceivers(std::span<const Mate> mates, int self, std::string_view team, Vec3 from, float range, bool flat);

// 黒板の名前の値 (条件の式が読む。docs/GAME_AI.md 2 章の表: 日本語と英語の両方)。`self`: 自分の位置 (距離を出す)。
// 決まった名前でも自分の値でもない: nullopt。
std::optional<double> BoardValue(const Board& b, Vec3 self, std::string_view name);
// 自分の値 (無い: nullptr)。
float* FindValue(Board& b, std::string_view name);
const float* FindValue(const Board& b, std::string_view name);
// 決まった名前か (自分の値に同じ名前を付けられないように)。
bool IsBuiltinName(std::string_view name);

// 気づくタグの物のうち、見えた物から相手を選ぶ: 今の相手がいればそのまま、いなければ一番近い物。無い: 0。
struct Candidate {
    int entity = 0;
    Vec3 at{0, 0, 0};
    float distance = 0;
};
int ChooseTarget(std::span<const Candidate> visible, int current);

// 調べる番か: AI ごとに少しずらして、`interval` 秒ごと (0 以下: 毎刻み)。`clock` はその AI が持つ (次の番までの秒)。
bool CheckDue(float& clock, float interval, float dt);
// 初めの番までの秒 (エンティティの番号でずらす: 同じ刻みに全員が光線を撃たない)。
float FirstCheck(int entity, float interval);

}  // namespace rm::game_ai
