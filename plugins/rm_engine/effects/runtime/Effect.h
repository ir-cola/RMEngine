#pragma once
// エフェクト - .rmeffect (設計 docs/EFFECTS.md): 爆発・斬撃・魔法のような見た目の出来事 1 つを、材料 (パーティクル・板・輪 …)
// を時間の帯に並べてまとめたもの (お手本は Effekseer)。
//
//   エフェクト「爆発」              0s    0.5s    1.0s
//    ├ 閃光 (板)                   [██]
//    ├ 衝撃波 (輪)                 [███████]
//    └ 火 (パーティクル → .rmparticle) [██████████]
//
// 材料の値は「始めの値・終わりの値・曲線」(FloatTrack / ColorTrack): 帯の中の割合 u = (t - start) / duration を曲線に通して混ぜる。
// JSON で保存する (reflect: 憲法 9)。知らないキーは書き戻す (憲法 6)。ここは純粋 (GPU もゲーム制作も知らない):
// tests/TestEffects.cpp でテストする。

#include "base/Ease.h"
#include "base/Math.h"
#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::effects {

// 材料の種類 (段階 E1: パーティクル・板・輪。docs/EFFECTS.md 2-2)。
RM_ENUM(Label="材料の種類")
enum class ItemKind {
    RM_ITEM(Label="パーティクル") Particle,  // .rmparticle を帯の間だけ出す (稲妻・ビームもここから)
    RM_ITEM(Label="板") Board,               // 絵 1 枚 (魔法陣・閃光)
    RM_ITEM(Label="輪っか") Ring,                // 広がる輪・筒 (衝撃波・光の柱)
};

// 始めから終わりまでの曲線。並びと番号は base/Ease.h の EaseCurve と同じ (Tween・タイムラインと同じ一覧)。
RM_ENUM(Label="曲線")
enum class EffectEase {
    RM_ITEM(Label="一定") Linear,
    RM_ITEM(Label="ゆっくり始まる") In,
    RM_ITEM(Label="ゆっくり終わる") Out,
    RM_ITEM(Label="ゆっくり始まって終わる") InOut,
    RM_ITEM(Label="はねる") Bounce,
    RM_ITEM(Label="行き過ぎて戻る") Back,
};
static_assert(static_cast<int>(EffectEase::Back) == static_cast<int>(EaseCurve::Back));
inline EaseCurve CurveOf(EffectEase e) { return EaseCurveOf(static_cast<int>(e)); }

RM_ENUM(Label="重ね方")
enum class ShapeBlend {
    RM_ITEM(Label="足して光らせる") Add,
    RM_ITEM(Label="普通に重ねる") Alpha,
};

// 絵が無い板の形 (シェーダーで描く)。
RM_ENUM(Label="板の形")
enum class BoardShape {
    RM_ITEM(Label="ぼんやりした丸") SoftCircle,
    RM_ITEM(Label="くっきりした丸") Circle,
    RM_ITEM(Label="輪の線") RingLine,
    RM_ITEM(Label="光の十字") Flare,
    RM_ITEM(Label="四角") Square,
};

RM_ENUM(Label="向き")
enum class Facing {
    RM_ITEM(Label="カメラを向く") Camera,
    RM_ITEM(Label="寝かせる (上を向く)") Flat,
    RM_ITEM(Label="物の向き (前を向く)") Object,
};

// 始めの値・終わりの値・曲線。
RM_STRUCT(Label="値の変わり方")
struct FloatTrack {
    RM_PROPERTY(Edit, Label="始め", Step=0.05) float from = 1;
    RM_PROPERTY(Edit, Label="終わり", Step=0.05) float to = 1;
    RM_PROPERTY(Edit, Label="曲線") EffectEase ease = EffectEase::Linear;
};

RM_STRUCT(Label="色の変わり方")
struct ColorTrack {
    RM_PROPERTY(Edit, Label="始めの色") Color from{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="終わりの色") Color to{1, 1, 1, 0};
    RM_PROPERTY(Edit, Label="曲線") EffectEase ease = EffectEase::Linear;
};

RM_STRUCT(Label="材料")
struct EffectItem {
    RM_PROPERTY(Edit, Label="名前") std::string name = "材料";
    RM_PROPERTY(Edit, Label="使う") bool enabled = true;
    RM_PROPERTY(Edit, Label="種類") ItemKind kind = ItemKind::Board;
    RM_PROPERTY(Edit, Label="始まる時刻 (秒)", Tooltip="エフェクトを出してから、この材料が始まるまで", Min=0, Max=3600, Step=0.01) float start = 0;
    RM_PROPERTY(Edit, Label="長さ (秒)", Tooltip="パーティクルは粒を出す長さ (出た粒は寿命まで残ります)", Min=0.01, Max=3600, Step=0.01) float duration = 1;
    RM_PROPERTY(Edit, Label="物に付いていく", Tooltip="外すと、この材料が始まった時の場所に残ります (走りながら出した煙が置いていかれる)") bool follow = true;
    RM_PROPERTY(Edit, Label="位置のずれ", Tooltip="エフェクトの所 (物の向きで) からずらす") Vec3 offset{0, 0, 0};
    RM_PROPERTY(Edit, Label="回転のずれ (度)", Tooltip="X 軸 → Y 軸 → Z 軸 の順に回します") Vec3 rotation{0, 0, 0};
    // パーティクル。
    RM_PROPERTY(Edit, Label="パーティクル", Tooltip="帯の間だけ出すパーティクル (.rmparticle)。「パーティクル」のタブで作ります", AssetKind=".rmparticle", ShowIf="kind=Particle")
    AssetRef particle;
    RM_PROPERTY(Edit, Label="粒の速さ", Tooltip="パーティクルの時間の進み方の倍率", Min=0, Max=10, Step=0.05, ShowIf="kind=Particle") float particleSpeed = 1;
    // 板・輪。
    RM_PROPERTY(Edit, Label="絵", Tooltip="貼る画像 (無ければ板は「板の形」、輪は縁をぼかした帯)。白っぽい絵なら、色がそのまま付きます", AssetKind="image", ShowIf="kind=Board|Ring")
    AssetRef image;
    RM_PROPERTY(Edit, Label="重ね方", ShowIf="kind=Board|Ring") ShapeBlend blend = ShapeBlend::Add;
    RM_PROPERTY(Edit, Label="色", ShowIf="kind=Board|Ring") ColorTrack color;
    RM_PROPERTY(Edit, Label="向き", ShowIf="kind=Board|Ring") Facing facing = Facing::Camera;
    RM_PROPERTY(Edit, Label="板の形", Tooltip="絵が無いときの形", ShowIf="kind=Board") BoardShape shape = BoardShape::SoftCircle;
    RM_PROPERTY(Edit, Label="大きさ (m)", Tooltip="板の幅と高さ", ShowIf="kind=Board") FloatTrack size;
    RM_PROPERTY(Edit, Label="回転 (度)", Tooltip="板をその面の中で回す", ShowIf="kind=Board") FloatTrack spin{0, 0, EffectEase::Linear};
    RM_PROPERTY(Edit, Label="半径 (m)", Tooltip="輪の真ん中の線までの半径", ShowIf="kind=Ring") FloatTrack radius{0.2f, 3, EffectEase::Out};
    RM_PROPERTY(Edit, Label="太さ (m)", Tooltip="輪の帯の幅", ShowIf="kind=Ring") FloatTrack width{0.6f, 0.05f, EffectEase::Linear};
    RM_PROPERTY(Edit, Label="筒の高さ (m)", Tooltip="0: 平らな輪。あると、その高さの筒 (光の柱)", ShowIf="kind=Ring") FloatTrack height{0, 0, EffectEase::Linear};
    RM_PROPERTY(Edit, Label="縁のぼかし", Tooltip="帯の両端を薄くする割合 (絵が無いとき)", Min=0, Max=1, Step=0.05, ShowIf="kind=Ring") float softness = 0.6f;
    RM_PROPERTY(Edit, Label="分割数", Tooltip="輪を何角形で作るか (多いほどなめらか)", Min=3, Max=256, ShowIf="kind=Ring") int segments = 64;
};

RM_STRUCT(Label="エフェクト")
struct Effect {
    RM_PROPERTY(Edit, Label="くり返す", Tooltip="一番遅い材料が終わったら、始めからもう一度 (焚き火・オーラ)。その場に出したエフェクトはくり返しません") bool loop = false;
    RM_PROPERTY(Label="材料") std::vector<EffectItem> items;  // タブ「エフェクト」の段の順 (上から)
};

// ファイル全体 (エフェクトの周りの種類と形式)。
RM_STRUCT(Label="エフェクトのファイル")
struct EffectFile {
    RM_PROPERTY() std::string kind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Label="エフェクト") Effect effect;
};

// ファイル (.rmeffect): {"kind": "rm_engine.effect", "format": 1, "effect": {...}}。
inline constexpr char kEffectExtension[] = ".rmeffect";
inline constexpr char kEffectKind[] = "rm_engine.effect";
// エフェクトでなければ nullopt (と *error に日本語)。知らないキーは `unknowns` に (WriteEffect が書き戻す)。
std::optional<Effect> ReadEffect(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteEffect(const Effect& effect, const reflect::Unknowns* unknowns = nullptr);

// --- 時間 (純粋) -------------------------------------------------------------------------------------------

// エフェクトの長さ: 使う材料の帯の一番遅い終わり (材料が無い: 0)。
float EffectLength(const Effect& effect);
// 帯の中の割合 (0..1)。帯の外・使わない材料: nullopt (終わりちょうどは外: 次の材料へ渡す)。
std::optional<float> ItemProgress(const EffectItem& item, float t);
// 帯の中か。
inline bool ItemActive(const EffectItem& item, float t) { return ItemProgress(item, t).has_value(); }

// 時刻を `dt` だけ進める。くり返すなら長さで折り返す (回数を `wraps` に)。くり返さないなら止めない (終わりの後も進む:
// 粒が消えるまで待つのは呼ぶ側)。長さ 0 のくり返し: 0 のまま。
struct Stepped {
    float time = 0;
    int wraps = 0;
};
Stepped StepTime(float time, float dt, float length, bool loop);

// --- 値 (純粋) ----------------------------------------------------------------------------------------------

float Sample(const FloatTrack& track, float u);
Color Sample(const ColorTrack& track, float u);

// --- 新しいエフェクト ---------------------------------------------------------------------------------------

// 新しいエフェクト (作成 ▸ エフェクト): 光の板 1 枚と広がる輪 1 つ。
Effect NewEffect();
// タブの「作る」と「＋ 材料」に出す見本。名前は日本語 (画面では TrU8 を通す)。
struct EffectPreset {
    const char* title;
    Effect (*make)();
};
std::vector<EffectPreset> EffectPresets();

}  // namespace rm::effects
