#pragma once
// ゲーム制作 × アニメーション - ゲームが動いている間の 1 つのアニメーター (docs/ANIMATION.md 段階 2)。
// Play・書き出したゲームでは、姿勢はここで 1 フレームに 1 回だけ決まる (システム「アニメーション」:
// AnimationSystem.h)。描く画面 (AnimatorPoser) はその骨の行列を使うだけ、スクリプト (RMAnim.h) はここを
// 動かす。止まっているエディターのプレビューはここを使わない (AnimatorPoser のプレビューの時計)。
// 純粋 (描画もファイルもシーンもない)。tests/TestGameAnimation.cpp でテストする。
//
//   1 フレーム:  StepAnimator  時刻を進める → 通ったイベント → 骨の行列 (と、その版)
//   スクリプト:  PlayClip (クロスフェード)・Pause・SetSpeed / SetLoop (部品の欄に書く)・SetTime
//
// 部品の欄 (Animator) は Play 中も見えていて、変えればそのまま効く: クリップの名前を変えると (スクリプトの
// PlayClip も欄を書き換える) そのクリップを流し直す。

#include "rm_engine/animation/runtime/RulesRun.h"
#include "rm_engine/animation3d/runtime/Player.h"
#include "rm_engine/animation3d/runtime/Spring.h"
#include "rm_engine/game_x_animation/runtime/Animator.h"
#include "rm_engine/space3d/runtime/Skeleton.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_x_animation {

// 状態とルールの今 (rulesId・rules・params・state・checks・blend …) は 2D と同じ animation::RulesRun (docs/ANIMATION.md 7-4)。
struct AnimatorRun : animation::RulesRun {
    int owner = 0;  // このアニメーターのエンティティ (部品が写されたら、写した先は新しく作る)
    // モデル (システムが読む)。skin が null: まだ読んでいない / 骨が無い。
    std::string model;  // そのアセット id
    bool failed = false;  // 読めなかった (同じモデルのうちは、もう読まない)
    std::shared_ptr<const space3d::SkinData> skin;
    std::shared_ptr<const std::vector<space3d::Clip>> clips;
    animation3d::Player player;

    bool started = false;      // 最初のクリップを流した
    std::string playing;       // 今流しているクリップの欄の値 (Animator::clip。変わったら流し直す)
    float askedFade = 0;       // スクリプトの PlayClip が頼んだ、次に流し直すときのフェード (秒)
    bool asked = false;        // スクリプトが流すことを頼んだ (始めから流す が外れていても流す)
    bool paused = false;       // スクリプトの Pause、または 始めから流す が外れている
    std::string missing;       // 見つからないと知らせたクリップの名前 (システムが知らせる)
    bool dirty = false;        // スクリプトが時刻を置いた: 次の StepAnimator で骨の行列を作り直す
    bool toldPlaying = false;  // 動かしたことを 1 度知らせた (システム)

    // 重ねるレイヤー (段階 4。rules->layers と同じ並び): それぞれ自分の再生・状態・ルール。
    struct Layer : animation::StateRun {
        animation3d::Player player;
        std::vector<float> mask;  // 骨ごと (モデルを読んだときに作る)
        float weight = 0;         // 今の重み
        animation3d::Pose base;   // 足す基準「クリップの最初のコマ」の姿勢と形の重み (毎フレーム作る)
        std::vector<float> baseMorphs;
    };
    std::vector<Layer> layers;
    animation3d::Pose rest;  // 休みの姿勢 (足すレイヤーの基準)

    // 出すもの: スキンの行列 (GPU へ)、骨の行列 (モデルの空間。骨に付ける・BonePosition)、姿勢の版、動いたか。
    std::vector<space3d::BoneMatrix> bones;
    uint64_t version = 0;  // 0: まだ骨の行列が無い
    bool moving = false;

    // ルートモーション (段階 5。docs/ANIMATION.md 7-1)。体だけが動かす (レイヤーは根を消すだけ)。
    animation3d::RootDelta root;  // 直前の StepAnimator で根が動いた分 (モデルの空間。止まっている: 0)
    bool rootActive = false;      // ... 動かすクリップに重みがあった
    Vec3 rootWorld{0, 0, 0};      // システムがワールドにしたもの (スクリプトの RootDelta・タブの「今」)
    float rootDt = 0;             // ... その秒数
    bool rootMoved = false;       // 前のフレームに動かした (止まったら 1 度だけ 0 を渡す)
    float rootTravel = 0;         // 動かした横の距離の合計 (システム。1 度だけ知らせる)
    // 速さを合わせる: 前のフレームの位置 (ワールド) と、ならした横の速さ。
    Vec3 lastPosition{0, 0, 0};
    float measuredSpeed = 0;
    bool measured = false;
    bool toldRoot = false;
    // スクリプトの SetLayerWeight (レイヤーの名前 → 重み。ルールの重みより強い。消すと元に戻る)。
    std::vector<std::pair<std::string, float>> layerWeights;

    // IK (段階 6。部品「IK」: AnimatorIk.h)。スクリプトが置いた目標と重み・足の高さのならし・作業の骨の行列。
    // ブレンドシェイプ (段階 6): 今の重み (SkinData::morphs の並び。クリップ・レイヤー・スクリプトの上書きの後) と、
    // スクリプトの SetBlendShape の上書き (形の名前 → 重み。クリップより強い)。
    std::vector<float> morphs;
    std::vector<std::pair<std::string, float>> morphOverride;

    // スクリプトの SetBone (モデルの空間。クリップとレイヤーの後、IK と揺れの前に入れる。消すまで残る)。
    struct BoneSet {
        std::string name;
        int bone = -1;             // 骨の番号 (BindModel の後に引く。-1: まだ・無い)
        bool hasPosition = false;  // false: 回転だけ (位置は親の骨について行く)
        Vec3 position{0, 0, 0};
        space3d::Quat rotation{};
    };
    std::vector<BoneSet> boneSets;

    // 外から置く姿勢 (つなぎ アニメーション × 物理 のラグドール: docs/RAGDOLL.md 6 章)。骨の番号とモデルの空間の行列の組を、
    // SetBone の後・IK と揺れの前に、重み `weight` (0..1) で入れる (animation3d::DriveModelPose)。置く側が毎フレーム書く。
    // weight が 0 より大きい間は毎フレーム姿勢を作り (間引かない)、`full` (全身) ならルートモーションと IK を止める。
    struct PoseDrive {
        std::vector<int> bones;
        std::vector<space3d::Mat4> model;
        float weight = 0;
        bool full = false;
        // 置く前の姿勢の骨の行列 (全部の骨。モデルの空間)。drive がある間の StepAnimator が書く (パワードと一部だけが目標にする)。
        std::vector<space3d::Mat4> before;
        bool Active() const { return weight > 0 && !bones.empty(); }
    } drive;

    struct IkScript {
        std::string chain;       // 鎖の名前
        bool hasTarget = false;  // SetIkTarget した (目標はワールド)
        Vec3 target{0, 0, 0};
        float weight = -1;       // 0..1 (負: 部品の重みのまま)
    };
    struct IkState {
        std::vector<IkScript> script;
        bool lookAt = false;     // スクリプトの LookAt (「向ける」の鎖すべて)
        Vec3 lookAtTarget{0, 0, 0};
        float lookAtWeight = 1;
        std::vector<float> offset;  // 地面の鎖ごとの、ならした足の高さのずれ (ワールドの m)
        float pelvis = 0;           // ならした腰の下げ (m)
        std::vector<space3d::Mat4> model;
        bool active = false;        // 直前のフレームに IK をかけた
    } ik;

    // 遠い物を間引く (段階 7)。画面が知らせた大きさ (このフレームの一番大きいもの・知らせた数・1 度でも知らせたか)、
    // このフレームに姿勢を作らない (前の骨の行列のまま: StepAnimator が見る)、間引いたフレームの数 (デバッグ)。
    float sightMax = 0;
    int sightReports = 0;
    bool everSeen = false;
    float screen = 1;
    bool skipPose = false;
    uint64_t skippedPoses = 0;
    // 間引いたフレームの秒数の合計と、このフレームの姿勢までの秒数 (= 合計 + このフレームの dt)。揺れる骨と IK のならしは
    // poseDt で進む (間引いている間も、ふつうの速さで揺れる)。
    float skippedDt = 0;
    float poseDt = 0;

    // 揺れる骨 (段階 6。部品「揺れる骨」: AnimatorSprings.h)。鎖と揺れの今・作り直す鍵・スクリプトの ResetSprings。
    animation3d::SpringState springs;
    std::string springsKey;
    bool springReset = false;
    std::vector<space3d::Mat4> springModel;
};

// 部品のゲームの間の再生 (無い・別のエンティティから写されたものなら新しく作る)。
AnimatorRun& RunOf(Animator& a, int entity);

// 読んだモデルをつなぐ (流していたものは止まり、次の StepAnimator で欄のクリップを始めから)。
void BindModel(AnimatorRun& run, std::shared_ptr<const space3d::SkinData> skin, std::shared_ptr<const std::vector<space3d::Clip>> clips);

// 1 フレーム (dt 秒。ゲームの時間の速さを掛けたもの)。通ったイベントを `fired` に足す (そのクリップの
// Clip::events の中のもの。次の BindModel まで持つ)。姿勢が変わったら新しい版を `next` から取る。
// 骨が無い (まだ読んでいない) ときは何もしない。
// `post` (null でなく中身があれば): 体とレイヤーを重ねた後、行列にする前の姿勢を直す (IK・揺れ。段階 6)。
// あるときは毎フレーム姿勢を作り直す。直したら true を返す。
using PoseHook = std::function<bool(animation3d::Pose& pose)>;
void StepAnimator(AnimatorRun& run, const Animator& a, float dt, std::vector<const space3d::ClipEvent*>& fired, uint64_t (*next)(),
                  const PoseHook* post = nullptr);

// スクリプトの PlayClip: 欄の clip を `clip` にして、`fade` 秒かけてそれへ移る (同じクリップでも始めから)。
// 一時停止も解く。モデルをまだ読んでいなければ、読んだときに流す。モデルにそのクリップが無いと false
// (読んでいないときは true: 分からない)。
bool PlayClip(AnimatorRun& run, Animator& a, std::string_view clip, float fade);
// 今のクリップの長さ (秒。無ければ 0) と、ループでないクリップが端まで流れたか。
float Duration(const AnimatorRun& run);
bool Ended(const AnimatorRun& run, const Animator& a);
// モデルの空間の骨の行列 (直前の StepAnimator のもの)。名前の骨が無い・まだ無い: null。
const space3d::Mat4* BoneModelMatrix(const AnimatorRun& run, std::string_view bone);

// --- 状態とルール (docs/ANIMATION.md 段階 3) ---
// 状態とルールをつなぐ (null: 外す)。パラメーターは初めの値 (スクリプトが先に入れた値はその上に)、1 つ目の状態
// から始める (その状態のクリップ・ループ・速さを欄に書いて流す。流し始める前にスクリプトが PlayClip で頼んだ
// クリップがあれば、それを残して状態だけ 1 つ目にする)。
void BindRules(AnimatorRun& run, Animator& a, std::shared_ptr<const animation::CompiledController> rules);
// 1 フレーム (StepAnimator の前): 今の状態の t と ended を出してルールを調べ、移るなら先の状態へ (フェードつき)。
void StepAnimatorRules(AnimatorRun& run, Animator& a, float dt);
// 状態へ直に移る (スクリプトの Play: ルールを飛ばす。次のフレームからルールがまた働く)。無い名前: false。
bool PlayState(AnimatorRun& run, Animator& a, std::string_view state, float fade);
// 今の状態の中の割合 (0..1。クリップの長さに対する時刻) と、今の状態の名前 (無し: 空)。
float StateFraction(const AnimatorRun& run);
std::string_view StateName(const AnimatorRun& run);
// パラメーター (ルールを読む前なら、読んだときに入れる)。無い名前: false (読む前は true)。
bool SetRuleParam(AnimatorRun& run, std::string_view name, float value, bool trigger);
float RuleParam(const AnimatorRun& run, std::string_view name);
// レイヤーの重みをスクリプトから (数でない・負の数: 外してルールの重みに戻す)。無い名前でも覚えておく (読んだら効く)。
void SetLayerWeight(AnimatorRun& run, std::string_view layer, float weight);
// 今のレイヤーの重み (無い名前: 0)。
float LayerWeightOf(const AnimatorRun& run, std::string_view layer);
// ブレンドシェイプをスクリプトから上書き (数でない・負の数: 外してクリップの値に戻す)。今の重み (無い名前: 0)。
void SetBlendShape(AnimatorRun& run, std::string_view name, float weight);
float BlendShapeOf(const AnimatorRun& run, std::string_view name);
// 骨をスクリプトから置く (モデルの空間。position が null: 回転だけ)。クリップとレイヤーの姿勢より強く、その上に IK と揺れが
// かかる。置いた骨の子は、置いた所からついて来る。同じ値ならこのフレームの姿勢は作り直さない。数でない値は無視して false。
bool SetBone(AnimatorRun& run, std::string_view bone, const Vec3* position, space3d::Quat rotation);
// 置くのをやめる (空: 全部)。
void ClearBone(AnimatorRun& run, std::string_view bone);

}  // namespace rm::game_x_animation
