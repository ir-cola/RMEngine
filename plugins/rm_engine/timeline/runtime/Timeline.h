#pragma once
// タイムライン (カットシーン) のファイル (.rmtimeline) の型と読み書き、純粋な計算 (docs/TIMELINE.md)。
// 横に時間・縦にトラック。トラックは「役」(扉・主人公 …) を持ち、部品「タイムラインを流す」が役をシーンの物に結ぶ。
// 純粋: 画面もシーンもサービスも知らない - tests/TestTimeline.cpp。
//
//   キーの間の値            SampleMotion     キーごとの「次のキーまでの曲線」(base/Ease.h の式 + 止まる)
//   帯の中か                ActiveAt         有効のトラック (帯の間だけ有効)
//   通り過ぎたイベント      EventsCrossed    from < 時刻 <= to (from が 0 より前なら 0 も入る)
//   時間を進める            StepTime         繰り返しの折り返し・終わり

#include "base/Ease.h"
#include "base/Math.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::timeline {

inline constexpr char kTimelineKind[] = "rm_engine.timeline";
inline constexpr char kTimelineExtension[] = ".rmtimeline";
inline constexpr float kMaxLength = 3600;  // 1 本の長さの上限 (秒)

RM_ENUM(Label="トラックの種類")
enum class TrackKind {
    RM_ITEM(Label="物の動き") Motion,  // 位置・回転・大きさのキー
    RM_ITEM(Label="有効") Active,      // 帯の間だけ有効
    RM_ITEM(Label="イベント") Event,   // スクリプトの OnEvent へ
};

RM_ENUM(Label="値の取り方")
enum class MotionSpace {
    RM_ITEM(Label="ここへ (そのままの値)") Absolute,
    RM_ITEM(Label="流し始めた時の値からの差") Relative,  // 位置・回転は足す。大きさは掛ける (1 = そのまま)
};

// キーから次のキーまでの曲線。並びの最初の 6 つは base/Ease.h の EaseCurve と同じ番号。
RM_ENUM(Label="次のキーまでの曲線")
enum class KeyEase {
    RM_ITEM(Label="一定") Linear,
    RM_ITEM(Label="ゆっくり始まる") In,
    RM_ITEM(Label="ゆっくり終わる") Out,
    RM_ITEM(Label="ゆっくり始まって終わる") InOut,
    RM_ITEM(Label="はねる") Bounce,
    RM_ITEM(Label="行き過ぎて戻る") Back,
    RM_ITEM(Label="止まる") Hold,  // 次のキーまで値を変えない (次のキーの時刻で跳ぶ)
};
static_assert(static_cast<int>(KeyEase::Back) == static_cast<int>(EaseCurve::Back));

RM_STRUCT(Label="キー")
struct TimelineKey {
    RM_PROPERTY(Edit, Label="時刻 (秒)", Min=0, Max=3600) float time = 0;
    RM_PROPERTY(Edit, Label="位置") Vec3 position{0, 0, 0};
    RM_PROPERTY(Edit, Label="回転", Tooltip="度 (X → Y → Z)。360 より大きくても回ります") Vec3 rotation{0, 0, 0};
    RM_PROPERTY(Edit, Label="大きさ", Tooltip="倍") Vec3 scale{1, 1, 1};
    RM_PROPERTY(Edit, Label="次のキーまでの曲線", Tooltip="このキーから次のキーまでの動き方。止まる: 次のキーまで値を変えません") KeyEase ease = KeyEase::InOut;
};

RM_STRUCT(Label="帯")
struct TimelineSpan {
    RM_PROPERTY(Edit, Label="始め", Tooltip="秒", Min=0, Max=3600) float start = 0;
    RM_PROPERTY(Edit, Label="終わり", Tooltip="秒", Min=0, Max=3600) float end = 1;
};

RM_STRUCT(Label="イベントのキー")
struct TimelineEvent {
    RM_PROPERTY(Edit, Label="時刻 (秒)", Min=0, Max=3600) float time = 0;
    RM_PROPERTY(Edit, Label="名前", Tooltip="スクリプトの OnEvent に届く名前 (e.Is(\"…\"))") std::string name = "Event";
    RM_PROPERTY(Edit, Label="数値", Tooltip="e.number") float number = 0;
    RM_PROPERTY(Edit, Label="文字", Tooltip="e.text") std::string text;
};

RM_STRUCT(Label="トラック")
struct TimelineTrack {
    RM_PROPERTY(Edit, Label="役", Tooltip="部品「タイムラインを流す」の割り当てで、シーンの物に結びます (割り当てが無ければ同じ名前の物)。イベントは空でもよい (部品を持つ物へ)")
    std::string role;
    RM_PROPERTY(Edit, Label="種類") TrackKind kind = TrackKind::Motion;
    RM_PROPERTY(Edit, Label="止める", Tooltip="入れると、このトラックは流しません (試しに外すとき)") bool mute = false;
    RM_PROPERTY(Edit, Label="値の取り方", Tooltip="ここへ: キーの値そのもの / 差: 流し始めた時の値に足す (大きさは掛ける)", ShowIf="kind=Motion")
    MotionSpace space = MotionSpace::Absolute;
    RM_PROPERTY(Edit, Label="位置を動かす", ShowIf="kind=Motion") bool position = true;
    RM_PROPERTY(Edit, Label="回転を動かす", ShowIf="kind=Motion") bool rotation = true;
    RM_PROPERTY(Edit, Label="大きさを動かす", ShowIf="kind=Motion") bool scale = false;
    RM_PROPERTY(Edit, Label="キー", ShowIf="kind=Motion") std::vector<TimelineKey> keys;
    RM_PROPERTY(Edit, Label="帯", Tooltip="この間だけ有効。帯の外は無効", ShowIf="kind=Active") std::vector<TimelineSpan> spans;
    RM_PROPERTY(Edit, Label="イベント", ShowIf="kind=Event") std::vector<TimelineEvent> events;
};

// ファイルの形 (kind と format を付けた物)。アセットのパネルで選ぶとインスペクターにこの欄が出る。
RM_STRUCT(Label="タイムライン")
struct TimelineFile {
    RM_PROPERTY() std::string kind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Edit, Label="長さ", Tooltip="秒。ここまで流すと終わります", Min=0.1, Max=3600) float length = 5;
    RM_PROPERTY(Edit, Label="トラック", Tooltip="タブ「タイムライン」で編集すると楽です") std::vector<TimelineTrack> tracks;
};

// 読む (kind が違う・JSON でない: nullopt。`error` に日本語)。
std::optional<TimelineFile> ReadTimeline(std::string_view bytes, std::string* error = nullptr, reflect::Unknowns* unknowns = nullptr);
std::string WriteTimeline(const TimelineFile& file, const reflect::Unknowns* unknowns = nullptr);
// 新しいファイル (長さ 5 秒・トラックなし)。
TimelineFile FreshTimeline();

// --- 計算 ------------------------------------------------------------------------------------------

// 物の動きの値 (位置・回転 (度)・大きさ)。
struct MotionValue {
    Vec3 position{0, 0, 0};
    Vec3 rotation{0, 0, 0};
    Vec3 scale{1, 1, 1};
    bool operator==(const MotionValue&) const = default;
};
MotionValue ValueOf(const TimelineKey& key);
// 時刻 t の値。キーは時刻の順でなくてよい (中で並べる)。最初のキーより前は最初の値、最後より後は最後の値。キーが無い: nullopt。
std::optional<MotionValue> SampleMotion(const std::vector<TimelineKey>& keys, float t);
// 曲線 (止まる は 0 のまま。最後だけ 1)。`k`: 0..1 の時間の割合。
float EaseKey(KeyEase ease, float k);
// 「差」のトラックの値を物に当てる値にする: 位置・回転は start + 差、大きさは start × 倍。ここへ: そのまま。
MotionValue ApplySpace(MotionSpace space, const MotionValue& sampled, const MotionValue& start);
// その逆 (記録: 物の値から、キーに書く値を作る。大きさの start が 0 の成分は 1)。
MotionValue KeyFromValue(MotionSpace space, const MotionValue& value, const MotionValue& start);

// 時刻 t が帯のどれかの中か (始め <= t < 終わり。終わりが始めより前の帯は入れ替えて見る)。
bool ActiveAt(const std::vector<TimelineSpan>& spans, float t);

// from から to まで進む間に通り過ぎたイベントの番号 (時刻の順。同じ時刻はファイルの順)。from < 時刻 <= to。
// `includeStart`: from ちょうどのものも入れる (流し始めた最初のフレーム: 時刻 0 のイベント)。to < from: 何もない。
std::vector<size_t> EventsCrossed(const std::vector<TimelineEvent>& events, float from, float to, bool includeStart = false);

// 時間を進めた結果。
struct TimeStep {
    float time = 0;        // 進めた後の時刻 (0..length)
    bool finished = false; // 終わりに着いた (繰り返さない: time = length)
    int wraps = 0;         // 繰り返して始めに戻った回数 (戻ったなら、イベントは [前, length] と [0, time] の 2 つ)
};
// 時刻 `t` を dt 秒進める。`loop`: 終わりで始めに戻る (長さが 0 以下: すぐ終わり)。dt が数でない・負: 0。
TimeStep StepTime(float t, float dt, float length, bool loop);

// 1 本の長さ (ファイルの長さ。数でない・0 以下: 0.1。上限 kMaxLength)。
float LengthOf(const TimelineFile& file);

}  // namespace rm::timeline
