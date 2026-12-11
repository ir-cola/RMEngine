#pragma once
// シーンの切り替えの演出 (docs/SCENE_TRANSITION.md): 設定 (RM_STRUCT: 保存・インスペクター・Undo はリフレクションから) と、
// 1 回の演出の進み方 (今の割合・幕の濃さ・切り替える時)。純粋: I/O も描画もしない - tests/TestSceneTransition.cpp。
// 形 (帯・丸・星・破片) は TransitionShapes.h、描くのは TransitionDraw.h (D2D)。
//
//   頼む (1 か所: Scripts.h の AskScene)          → BeginTransition
//   フレームの後 (1 か所: SwitchAskedScene)        → StepTransition (実時間) が true の時にシーンを読み、TransitionSwitched
//   描く (ゲームビュー・書き出したゲームの 1 本)    → LookOf
//
// 切り替える時は 2 通り:
//   幕 (フェード・モザイク・ワイプ / アイリスの「単色の幕」): 前半で閉じ、真ん中で切り替え、後半で開く。真ん中をまたいだ
//     フレームは時間を真ん中に引き戻す (閉じきらずに切り替わらない)。
//   のぞく (クロスフェード・スライド・画面割れ・絵で切る・ワイプ / アイリスの「次のシーンがのぞく」): 頼んだフレームに
//     前の画面を 1 枚写し (Capture)、次のフレームの初めに切り替えて、写したものを削る・動かす・割る。

#include "base/Ease.h"
#include "base/Math.h"
#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <cstdint>

namespace rm::game_production {

// 並びはスクリプトの rm::Transition::Kind (RmAbi.h の RM_TRANSITION_*) と同じ番号。
RM_ENUM(Label="切り替えの演出の種類")
enum class TransitionKind {
    RM_ITEM(Label="カット (演出なし)") Cut,
    RM_ITEM(Label="フェード") Fade,
    RM_ITEM(Label="クロスフェード") CrossFade,
    RM_ITEM(Label="ワイプ") Wipe,
    RM_ITEM(Label="アイリス") Iris,
    RM_ITEM(Label="スライド") Slide,
    RM_ITEM(Label="モザイク") Mosaic,
    RM_ITEM(Label="画面割れ") Crack,
    RM_ITEM(Label="絵で切る (ルール画像)") RuleImage,
};

RM_ENUM(Label="見え方")
enum class TransitionStyle {
    RM_ITEM(Label="単色の幕 (閉じてから開く)") Curtain,
    RM_ITEM(Label="次のシーンがのぞく") Reveal,
};

RM_ENUM(Label="アイリスの形")
enum class IrisShape {
    RM_ITEM(Label="丸") Circle,
    RM_ITEM(Label="星") Star,
};

RM_ENUM(Label="スライドの向き")
enum class SlideDirection {
    RM_ITEM(Label="左へ") Left,
    RM_ITEM(Label="右へ") Right,
    RM_ITEM(Label="上へ") Up,
    RM_ITEM(Label="下へ") Down,
};

// 並びと番号は base/Ease.h の EaseCurve と同じ (EaseCurveOf で移す)。
RM_ENUM(Label="速さの曲線")
enum class TransitionEase {
    RM_ITEM(Label="一定") Linear,
    RM_ITEM(Label="ゆっくり始まる") In,
    RM_ITEM(Label="ゆっくり終わる") Out,
    RM_ITEM(Label="ゆっくり始まって終わる") InOut,
    RM_ITEM(Label="はねる") Bounce,
    RM_ITEM(Label="行き過ぎて戻る") Back,
};
static_assert(static_cast<int>(TransitionEase::Back) == static_cast<int>(EaseCurve::Back));

RM_STRUCT(Label="シーンの切り替えの演出")
struct SceneTransition {
    RM_PROPERTY(Edit, Label="種類", Tooltip="カットは演出なし (すぐ切り替わる)。ほかはこの秒をかけて切り替わります")
    TransitionKind kind = TransitionKind::Fade;
    RM_PROPERTY(Edit, Label="秒", Tooltip="演出の長さ (実時間。ゲームの時間の速さが 0 でも進みます)。0 ならカットと同じ", Min=0, Max=30, Step=0.05, ShowIf="kind=Fade|CrossFade|Wipe|Iris|Slide|Mosaic|Crack|RuleImage")
    float seconds = 0.6f;
    RM_PROPERTY(Edit, Label="速さの曲線", Tooltip="行き過ぎて戻る・はねる でも、幕は透けません (0〜1 に収めます)", ShowIf="kind=Fade|CrossFade|Wipe|Iris|Slide|Mosaic|Crack|RuleImage")
    TransitionEase ease = TransitionEase::Linear;
    RM_PROPERTY(Edit, Label="幕の色", Tooltip="フェードの色・ワイプとアイリスの単色の幕の色", Min=0, Max=1, ShowIf="kind=Fade|Wipe|Iris")
    Color color{0, 0, 0, 1};
    RM_PROPERTY(Edit, Label="見え方", Tooltip="単色の幕: 閉じてから開く (真ん中で切り替える)。次のシーンがのぞく: 初めに切り替え、前の画面を形で削る", ShowIf="kind=Wipe|Iris")
    TransitionStyle style = TransitionStyle::Curtain;
    RM_PROPERTY(Edit, Label="角度", Tooltip="帯の進む向き (度)。0 で左から右、90 で上から下", Min=-360, Max=360, ShowIf="kind=Wipe")
    float angle = 0;
    RM_PROPERTY(Edit, Label="形", ShowIf="kind=Iris") IrisShape shape = IrisShape::Circle;
    RM_PROPERTY(Edit, Label="向き", Tooltip="前の画面が出ていく向き (次のシーンは反対から入ってくる)", ShowIf="kind=Slide")
    SlideDirection direction = SlideDirection::Left;
    RM_PROPERTY(Edit, Label="マス目の大きさ", Tooltip="一番粗いときのマス目の一辺 (ゲームの画面の DIP)", Min=2, Max=256, ShowIf="kind=Mosaic")
    float cell = 40;
    RM_PROPERTY(Edit, Label="破片の大きさ", Tooltip="破片のおよその大きさ (画面の短い辺に対する割合)。小さいほど細かく割れます (256 個まで)。割れ方は毎回違います", Min=0.03, Max=0.5, Step=0.01, ShowIf="kind=Crack")
    float shardSize = 0.15f;
    RM_PROPERTY(Edit, Label="絵", Tooltip="白黒の絵 (画像のアセット)。暗い所から順に次のシーンになります。画面いっぱいに伸ばして使います", AssetKind="image", ShowIf="kind=RuleImage")
    AssetRef image;
    RM_PROPERTY(Edit, Label="境目のぼかし", Tooltip="0 でくっきり。大きいほど境目がやわらかく混ざります", Min=0, Max=1, Step=0.01, ShowIf="kind=RuleImage")
    float softness = 0.1f;
};

// ゲームの設定の既定 (今までのゲームが変わらないように: カット)。
inline SceneTransition CutTransition() {
    SceneTransition t;
    t.kind = TransitionKind::Cut;
    return t;
}

// 数を欄の範囲 (RM_PROPERTY の Min / Max) に収めたもの。ファイルの読み込みと同じ関数を通る (スクリプトが渡した値に)。
SceneTransition Sanitized(const SceneTransition& how);
// 演出がある (カットでなく、秒が 0 より大きい)。
bool HasEffect(const SceneTransition& how);
// 初めに切り替える (前の画面を写して、その上に重ねる) もの。
bool SwitchesAtStart(const SceneTransition& how);
// その種類の名前 (ログ用。RM_ITEM の Label)。
const char* TransitionName(TransitionKind kind);

enum class TransitionPhase {
    Idle,     // 何もしていない
    Wait,     // (のぞく系) 次のシーンを裏で読み終わるのを待つ: まだ何も描かず、前の画面も写さない (docs/SCENE_LOADING.md 2 章)
    Capture,  // (のぞく系) この後に描くとき前の画面を写す。次の Step で切り替える
    Run,      // 進んでいる
};

// 1 回の演出の状態 (ゲームに 1 つ: ScriptWorld::transition。エディターの試し見はもう 1 つ)。
struct TransitionRun {
    SceneTransition how;
    TransitionPhase phase = TransitionPhase::Idle;
    bool switched = false;  // シーンを切り替えた (幕: 真ん中、のぞく: 初め)
    bool skipDt = false;    // 次の Step の秒を数えない (頼んだフレーム・シーンを読んだフレーム: 読む時間で飛ばない)
    bool waited = false;    // (Capture) 前の画面を写すフレームを 1 つ待った: 次の Step で切り替える
    float elapsed = 0;      // 実時間の秒
    uint64_t serial = 0;    // 演出ごとに増える (描く側: 写した画面・破片がどの演出のものか)
    uint32_t seed = 0;      // 画面割れの割れ方 (毎回違う。同じ演出の中ではどの描く道でも同じ)
    bool told = false;      // 後から来た頼みを捨てたことを知らせた (演出ごとに 1 回)

    bool Active() const { return phase != TransitionPhase::Idle; }
};

// 演出を始める。カット (演出なし) なら何もしない (Active() のまま false: 頼みはすぐ切り替わる)。
void BeginTransition(TransitionRun& run, const SceneTransition& how, uint32_t seed);
// 実時間で 1 フレーム進める。true: 今シーンを切り替える (ホストは読んでから TransitionSwitched を呼ぶ。読めなくても呼ぶ)。
bool StepTransition(TransitionRun& run, float realDt);
void TransitionSwitched(TransitionRun& run);
// (のぞく系) 次のシーンを読み終わるまで始めない (Wait)。読み終わったら StartAfterWait: 前の画面を写すところから。
// 幕の系は待たない (真ん中で止まって待つ: StepTransition が読み終わるまで毎フレーム true を返す)。
void WaitBeforeStart(TransitionRun& run);
void StartAfterWait(TransitionRun& run);
// ■: 全部捨てる (serial は続ける: 写した画面は使われない)。
void ResetTransition(TransitionRun& run);
// 進み具合 (0..1)。
float TransitionProgress(const TransitionRun& run);

// 今のフレームに描くもの (純粋: 描く道はこれだけを見る)。
struct TransitionLook {
    bool visible = false;   // 何か描く
    bool capture = false;   // 今の画面を写す (のぞく系の初め)
    bool snapshot = false;  // 写した前の画面を使う (のぞく系の切り替えた後)
    bool closing = false;   // 幕: 前半 (閉じている)
    float cover = 0;        // 幕: 閉じ具合 0..1 (1 = 全部隠れている)
    float amount = 0;       // のぞく: 進み具合 0..1 (曲線を通して 0..1 に収めたもの)
};
TransitionLook LookOf(const TransitionRun& run);

}  // namespace rm::game_production
