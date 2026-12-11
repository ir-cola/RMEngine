#pragma once
// Play の間の道 (docs/PATH.md 3・6 章): 部品「道に沿って動く」を毎フレーム進め、道の物の上に置く。シーンが持つ
// (Scene::PlayState: ■ でシーンのコピーごと消える。部品の RM_TRANSIENT の値もコピーごと消える)。
//
//   システム「道」(毎フレーム)   Advance        道を読み (焼いた線は道の部品が変わったときだけ焼き直す)、
//                                               進め、点で待ち、点のイベントを動く物のスクリプトの OnEvent へ送り、置く
//   スクリプト (rm::Path::Play …)  Prepare など   まだ始めていない物はそこで始める
//
// 進め方は純粋な関数 (StepFollower: シーンを知らない。テストは tests/TestPath.cpp)。物の位置と向きを読む / 書くのは
// 口 rm_engine.path.space のつなぎ (PathSpace.h)。道で動かす間は、口 rm_engine.path.mover に知らせる (物理: キネマティック)。
// 置くたびに、置く前と後の枠も mover に知らせる (moved: 動く床に乗った物を運ぶのは物理の側。docs/PATH.md 7 章)。
//
// 点の決まり (docs/PATH.md 3 章):
//   - 点に着いたら: 待つ (その点の「止まる (秒)」) → イベント (動く物のスクリプトの OnEvent。name: イベントの名前、
//     number: 点の番号、entity: 道の物)。線の始めと終わりの点でも待つ。同じ点で 2 度待たない (折り返した点など)
//   - Play の始め・SetDistance で置いた所が点の上なら、その点は済ませたことにする (待たない・送らない)
//   - 端: 線は始めと終わりの点、輪と円は始めの所 (道のり 0) が端。止まる: 端で止まる (輪と円は 1 周して) /
//     始めに戻る: 線は反対の端へ飛び (その点でも待つ)、輪と円はそのまま回る / 引き返す: 向きを変える
//   - 速さがマイナスの線の道は、「始める所」を終わりから数える (0: 終わりの点から逆に進む)
//
// 分岐と合流 (段階 ③。docs/PATH.md 8 章)。動く物が今走る道 (PathFollower::onPath) は「道」と別になることがある:
//   - 枝: 点で待ち終えて (イベントを送った後で) 決める。スクリプトの SetRoute (その 1 体。1 回使うと消える) >
//     点の「切り替える変数」(bool のグローバル変数。on なら枝) > 今の道のまま。枝へ移ると、枝の道の始めの点に着く
//     (その点でも待つ・イベント・枝)。進む向きが始め → 終わりのときだけ (逆に進む・引き返す間は枝へ行かない)
//   - 合流: 線の道の終わりの点で、待ち終えて枝も無ければ、「合流する道」の「合流する点」に着く (その点でも待つ・
//     イベント・枝: 前のエンジンは着いた点の枝を見落とした)。合流が無ければ「端に着いたら」。「始めに戻る」は「道」の始めへ
//   - 道を移るのは 1 フレームに kMaxHopsPerStep 回まで。超えたら (長さがほぼ 0 の輪) 止めてコンソールに 1 回
//   - 逆に進む・引き返すと分岐の組み合わせは勧めない: 戻りは今いる道をたどる (来た道は覚えない)

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/paths/runtime/PathSpace.h"

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::game_production {
class GlobalStore;
}

namespace rm::path {

// --- 純粋: 進め方 ------------------------------------------------------------------------------

// 点に着いて (待ち終えて) 送るイベント。
struct PathArrival {
    int point = -1;
    std::string event;
    int path = 0;  // その点の道の物 (分岐と合流のある StepFollower。段階 ① の StepFollower: 0)
};

// EntityRef → エンティティの id (空・大きすぎる: 0)。
int IdOf(const EntityRef& ref);

// 分岐と合流: 進め方が別の道へ移るときに見る道 1 本。
struct PathLeg {
    const PathLine* line = nullptr;                  // null: 使えない
    const std::vector<PathPoint>* points = nullptr;  // 待つ・速さ・イベント・枝 (円・無し: null でよい)
    int mergeTo = 0;                                 // 線の終わりで移る道の物 (0: なし)
    int mergePoint = 0;
};
// 道の部品と焼いた線から (合流は線の道だけ)。
PathLeg LegOf(const Path& path, const PathLine& line);
// 進め方が尋ねるもの (PathWorld が作る。テストは自分で)。
struct PathRouting {
    int own = 0;  // 動く物の「道」の物 (PathFollower::path)
    // 道の物 → その道 (使えない: line が null と *why)。
    std::function<PathLeg(int entity, std::string* why)> leg;
    // bool のグローバル変数の値 (無い・bool でない: nullopt)。
    std::function<std::optional<bool>(const std::string& name)> flag;
    // コンソールに知らせる (`key` ごとに 1 回は呼ぶ側が決める)。null: 知らせない。
    std::function<void(const std::string& key, const std::string& text)> tell;
};
// 1 フレームに道を移る回数の上限 (長さがほぼ 0 の輪で、1 フレームの中を回り続けないように)。
inline constexpr int kMaxHopsPerStep = 64;
struct PathStep {
    bool finished = false;  // 「止まる」で端に着いて止まった
    bool stuck = false;     // 道を移る回数が上限を超えたので止めた
    int hops = 0;           // このフレームに道を移った回数
};
// 分岐と合流のある 1 フレーム: 今の道 (f.onPath、0 は routing.own) を進め、点の枝・線の終わりの合流で道を移る。
// 今の道が使えなくなった: 「道」の始めに戻す (それも使えない: 動かない)。
PathStep StepFollower(PathFollower& f, const PathRouting& routing, float dt, std::vector<PathArrival>* arrivals);
// 今走っている道の物 (onPath が 0 なら「道」のもの)。
int CurrentPathOf(const PathFollower& f);

// Play の始め: 「始める所」へ置き、「Play で始める」なら動き出す (started = true)。`line`: 「道」の線 (今の道を「道」に戻し、
// スクリプトが決めた次の分岐も消す)。
void BeginFollower(PathFollower& f, const PathLine& line);
// 道のり `distance` に置く (輪と円は回し、線は 0..長さに収める)。待つのはやめる。点の上なら、その点は済ませたことにする。
void PlaceFollower(PathFollower& f, const PathLine& line, float distance);
// 進んでいる向き (+1 / -1): 速さの符号 × dir (速さ 0 は dir)。
int TravelSign(const PathFollower& f);
// 1 フレーム進める (playing のときだけ)。`points`: 道の点 (待つ・速さの倍率・イベント。円は空でよい)。
// `arrivals`: 待ち終えた点のイベント (名前が空のものは入れない。null: 捨てる)。
// true: このフレームに「止まる」で端に着いて止まった。分岐と合流は見ない (今の道 `line` だけ)。
bool StepFollower(PathFollower& f, const PathLine& line, const std::vector<PathPoint>& points, float dt, std::vector<PathArrival>* arrivals);

// 道の物のワールドの枠での、道のり `distance` の所 (位置と進む向き。`sign` < 0: 進む向きを逆に)。
PathPose WorldPoseAt(const PathLine& line, const PathFrame& frame, float distance, int sign = 1);

// 動く物を置く所 (ワールド)。
struct FollowerPlacement {
    Vec3 position{0, 0, 0};
    std::optional<Vec3> face;  // 前を向ける向き (向きの合わせ方が「変えない」: なし)
    Vec3 up{0, 1, 0};          // 3D の上
};
// 動く物の、道のり `distance` の所の置き方 (純粋。f は読むだけ): 位置 = 道の上 + 位置のずれ (道の物の軸の向き。
// 大きさは掛けない)、face = 向けたい向き (曲がる速さは使わない: すぐその向き。逆に進むときは逆向き。変えない・分からない: なし)、
// up = 3D の上 (横だけの向き・2D は +Y、ほかは道の物の +Y)。`flat2d`: 動く物の空間が 2D。
// Play (PlaceOnPath)・エディターの試し見が同じこれを使う (憲法 3)。
FollowerPlacement FollowerPoseAt(const PathFollower& f, const PathLine& line, const PathFrame& frame, bool flat2d, float distance);
// Play の 1 フレーム: 今の道のり f.distance で FollowerPoseAt し、向きは f.facingNow を曲がる速さで近づける (dt <= 0: すぐ)。
FollowerPlacement PlaceOnPath(PathFollower& f, const PathLine& line, const PathFrame& frame, bool flat2d, float dt);

// --- Play の間 --------------------------------------------------------------------------------

class PathWorld {
public:
    // 道の物を読んだもの。
    struct Resolved {
        int entity = 0;
        const PathSpaceInfo* space = nullptr;  // 道の物の枠を答えた空間
        PathFrame frame;
        const Path* path = nullptr;  // 道の物の部品 (次に部品を足す / 外すまで)
        const PathLine* line = nullptr;
    };
    // 道の物 `entity` を読む (焼いた線は、道の形が変わったときだけ焼き直す)。nullopt: 使えない (*why に理由)。
    std::optional<Resolved> ResolvePath(game_production::Scene& scene, const RuntimeRegistry* registry, int entity, std::string* why = nullptr);

    // 「道に沿って動く」が今走っている道 (onPath。0 なら「道」)。今の道が使えなくなっていたら「道」の始めに戻す。
    std::optional<Resolved> CurrentPath(game_production::Scene& scene, const RuntimeRegistry* registry, PathFollower& f, std::string* why = nullptr);

    // スクリプト: その物の「道に沿って動く」(まだ始めていなければ、ここで始める)。null: 無い・道が使えない (*why)。
    // `line`: 今走っている道の線 (分岐と合流で「道」と別のことがある)。
    PathFollower* Prepare(game_production::Scene& scene, const RuntimeRegistry* registry, int entity, const PathLine** line = nullptr,
                          std::string* why = nullptr);
    bool Play(game_production::Scene& scene, const RuntimeRegistry* registry, int entity, std::string* why = nullptr);
    bool Stop(game_production::Scene& scene, const RuntimeRegistry* registry, int entity);
    bool Playing(game_production::Scene& scene, const RuntimeRegistry* registry, int entity);
    bool SetDistance(game_production::Scene& scene, const RuntimeRegistry* registry, int entity, float distance, std::string* why = nullptr);
    // 次の分岐 (枝のある点) をその 1 体だけ決める: `path` がその点の枝なら枝へ、ほか (0 = 今の道のまま) は今の道のまま。
    // 1 回使うと消える。false: 動く物が無い・`path` (0 でない) が使える道でない (*why)。
    bool SetRoute(game_production::Scene& scene, const RuntimeRegistry* registry, int entity, int path, std::string* why = nullptr);

    // 1 フレーム (システム「道」)。`events`: 点のイベントの行き先 (null: 送らない)。`globals`: 枝の「切り替える変数」を読む
    // (null: どれも無い = 枝へはスクリプトの SetRoute だけ)。
    void Advance(game_production::Scene& scene, const RuntimeRegistry* registry, float dt, std::vector<game_production::SystemEvent>* events,
                 const game_production::GlobalStore* globals = nullptr);

private:
    struct Baked {
        Path shape;  // 焼いたときの道 (形を比べる)
        bool flat = false;
        PathLine line;
    };
    void Tell(const std::string& key, const std::string& text);

    std::unordered_map<int, Baked> baked_;    // 道の物 → 焼いた線
    std::unordered_set<int> moving_;          // mover の begin を呼んだ物
    std::unordered_set<int> refused_;         // mover が断った物
    std::unordered_set<int> finished_;        // 「止まる」で端に着いた物・道を移りすぎて止めた物 (Play でもう一度始めから)
    std::unordered_set<int> placeOnce_;       // 止まっていても次のフレームに置く物 (始めた・SetDistance)
    std::unordered_set<std::string> told_;
    bool toldStart_ = false;
    bool toldEvent_ = false;
};

// 再生中のシーンの道 (最初に使うときに作る)。
PathWorld& PathWorldOf(game_production::Scene& scene);

// システム「道」(SystemPhase::Frame)。
void RunPath(game_production::SystemContext& ctx);

}  // namespace rm::path
