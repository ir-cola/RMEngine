#pragma once
// パーティクル - エフェクト (.rmparticle、設計 docs/ANIMATION_PARTICLES.md 3): エミッターが並び、
// それぞれがモジュールの列を順に GPU で動かす。モジュールは HLSL (.rmfx - ModuleSource.h) で、
// 組み込みのものも同じ書き方なので、動かし方は 1 つだけ (憲法 3)。
//
//   エフェクト「炎」
//    └ エミッター「火」   いくつ、どのくらいの頻度で、どう描くか
//        ├ 形: 円すい      ← モジュール: その `param` がフィールド (ParticleValue: ここで決めた値)
//        ├ はじめの値
//        └ 色の変わり方
//
// JSON で保存する (reflect: 憲法 9)。モジュールの値は param の名前で持つので、param が変わった
// モジュール (新しい版、編集した .rmfx) でも、合うものはそのまま残る。もう無い param の値も
// 書かれたまま残す (その param が戻れば戻る)。

#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::particles {

RM_ENUM(Label="重ね方")
enum class ParticleBlend {
    RM_ITEM(Label="足して光らせる") Add,
    RM_ITEM(Label="普通に重ねる") Alpha,
};

RM_ENUM(Label="粒の形")
enum class ParticleShape {
    RM_ITEM(Label="ぼんやりした丸") SoftCircle,
    RM_ITEM(Label="くっきりした丸") Circle,
    RM_ITEM(Label="四角") Square,
    RM_ITEM(Label="星 (キラキラ)") Star,
    RM_ITEM(Label="煙 (むら)") Smoke,
};

RM_ENUM(Label="コマの進め方")
enum class ParticleSheet {
    RM_ITEM(Label="寿命に合わせて進める") OverLife,
    RM_ITEM(Label="粒ごとにランダムな 1 コマ") Random,
};

// エミッターが出すもの (2026-12-10): 粒 (モジュールの並びを GPU で動かす)、または線 (稲妻・ビーム:
// エミッターの所から終わりまで。CPU で形を決めて帯で描く - Lines.h)。線はモジュールを使わない。
RM_ENUM(Label="エミッターの種類")
enum class EmitterKind {
    RM_ITEM(Label="粒") Particles,
    RM_ITEM(Label="稲妻") Lightning,
    RM_ITEM(Label="ビーム") Beam,
};

// 粒をいつ出すか (サブエミッター、2026-12-10)。親は同じエフェクトの別のエミッター (名前で指す)。
// 親の粒が生まれた / 消えた / 当たったときは GPU の中で知らせ、子はそこから「1 回に出す数」ずつ出す
// (子の「1 秒に出す数」と「始めに一度に出す数」は使わない)。親の線が当たっている所からは、子の
// 「1 秒に出す数」で出す (レーザーの当たった所の火花)。
RM_ENUM(Label="粒を出すとき")
enum class SpawnTrigger {
    RM_ITEM(Label="自分で (1 秒に出す数)") Self,
    RM_ITEM(Label="親の粒が生まれたとき") ParentBirth,
    RM_ITEM(Label="親の粒が消えたとき") ParentDeath,
    RM_ITEM(Label="親の粒が当たったとき") ParentHit,
    RM_ITEM(Label="親の線が物に当たっている所") ParentLineHit,
};

// 稲妻・ビームの終わり。
RM_ENUM(Label="線の終わり")
enum class LineAim {
    RM_ITEM(Label="向きと長さ") Direction,
    RM_ITEM(Label="目標 (部品・スクリプト)") Target,
};

// param 1 つの値 (float は x; float3 は x y z; 色は x y z w = r g b a; bool は x != 0)。
RM_STRUCT(Label="モジュールの値")
struct ParticleValue {
    RM_PROPERTY() std::string name;
    RM_PROPERTY() float x = 0;
    RM_PROPERTY() float y = 0;
    RM_PROPERTY() float z = 0;
    RM_PROPERTY() float w = 0;
};

RM_STRUCT(Label="モジュール")
struct ParticleModule {
    // 組み込みモジュールの ID (BuiltinModules: "initial"、"shape_cone" など); 空: ファイルのもの。
    RM_PROPERTY() std::string builtin;
    RM_PROPERTY(Edit, Label="モジュールのファイル", Tooltip="HLSL で書いたモジュール (.rmfx)", AssetKind=".rmfx") AssetRef file;
    RM_PROPERTY(Edit, Label="使う", Tooltip="外すと、このモジュールを飛ばします") bool enabled = true;
    RM_PROPERTY() std::vector<ParticleValue> values;  // param の名前ごと; ここに無い param は初期値
};

RM_STRUCT(Label="エミッター")
struct ParticleEmitter {
    RM_PROPERTY(Edit, Label="名前") std::string name = "エミッター";
    RM_PROPERTY(Edit, Label="使う") bool enabled = true;
    RM_PROPERTY(Edit, Label="種類", Tooltip="粒: モジュールの並びで動く粒。稲妻・ビーム: エミッターの所から終わりまでの線 (物に当たると、そこで止まれます)")
    EmitterKind kind = EmitterKind::Particles;
    // サブエミッター (粒だけ)。
    RM_PROPERTY(Edit, Label="粒を出すとき", Tooltip="親のエミッターの粒が生まれた・消えた・当たったとき、その所から出します (花火・爆発の続き)。パーティクルのタブのエミッターの行の「親」からも選べます", ShowIf="kind=Particles")
    SpawnTrigger trigger = SpawnTrigger::Self;
    RM_PROPERTY(Edit, Label="親のエミッター", Tooltip="同じエフェクトのエミッターの名前", ShowIf="kind=Particles&trigger=ParentBirth|ParentDeath|ParentHit|ParentLineHit")
    std::string parent;
    RM_PROPERTY(Edit, Label="1 回に出す数", Tooltip="親の粒 1 つの知らせごとに出す数", Min=1, Max=1000, ShowIf="kind=Particles&trigger=ParentBirth|ParentDeath|ParentHit")
    int perEvent = 10;
    RM_PROPERTY(Edit, Label="親の速さを受け継ぐ", Tooltip="親の粒の速さの何倍を足すか (0: 足さない)", Min=0, Max=2, Step=0.05, ShowIf="kind=Particles&trigger=ParentBirth|ParentDeath|ParentHit")
    float inheritVelocity = 0;
    RM_PROPERTY(Edit, Label="親の色を掛ける", ShowIf="kind=Particles&trigger=ParentBirth|ParentDeath|ParentHit") bool inheritColor = false;
    RM_PROPERTY(Edit, Label="粒の数の上限", Tooltip="同時に出ている粒の数の上限。越えると古い粒から消えます (GPU のメモリ: 1 万個で 1 MB ほど)", Min=1, Max=1000000, ShowIf="kind=Particles")
    int capacity = 2000;
    RM_PROPERTY(Edit, Label="1 秒に出す数", Min=0, Max=1000000, ShowIf="kind=Particles&trigger=Self|ParentLineHit") float rate = 50;
    RM_PROPERTY(Edit, Label="始めに一度に出す数", Min=0, Max=1000000, ShowIf="kind=Particles&trigger=Self") int burst = 0;
    RM_PROPERTY(Edit, Label="1 回の長さ (秒)", Tooltip="この間だけ出します。くり返すなら、その後また始めから", Min=0.01, Max=100000) float duration = 5;
    RM_PROPERTY(Edit, Label="くり返す") bool loop = true;
    RM_PROPERTY(Edit, Label="重ね方") ParticleBlend blend = ParticleBlend::Add;
    RM_PROPERTY(Edit, Label="粒の形", ShowIf="kind=Particles") ParticleShape shape = ParticleShape::SoftCircle;
    RM_PROPERTY(Edit, Label="絵", Tooltip="粒に貼る画像 (無ければ「粒の形」)。白っぽい絵なら、色がそのまま付きます", AssetKind="image", ShowIf="kind=Particles") AssetRef image;
    RM_PROPERTY(Edit, Label="絵のコマ (横の数)", Tooltip="1 枚の画像にコマが並んでいるとき (煙や炎の連番): 横に並んだ数", Min=1, Max=64, ShowIf="kind=Particles") int sheetColumns = 1;
    RM_PROPERTY(Edit, Label="絵のコマ (縦の数)", Min=1, Max=64, ShowIf="kind=Particles") int sheetRows = 1;
    RM_PROPERTY(Edit, Label="コマの進め方", ShowIf="kind=Particles") ParticleSheet sheet = ParticleSheet::OverLife;
    RM_PROPERTY(Edit, Label="粒を描く", Tooltip="外すと、粒は描かずトレイルだけを描きます", ShowIf="kind=Particles") bool dots = true;
    RM_PROPERTY(Edit, Label="速さの向きに伸ばす (秒)", Tooltip="粒を、速さ × この秒だけ動く向きに長くします (火花・雨)。0 で丸いまま", Min=0, Max=10, Step=0.005, ShowIf="kind=Particles")
    float stretch = 0;
    RM_PROPERTY(Edit, Label="トレイル", Tooltip="粒が通った跡を帯で描きます (剣の軌跡・流れ星)", ShowIf="kind=Particles") bool trail = false;
    RM_PROPERTY(Edit, Label="トレイルの長さ (秒)", Tooltip="どれだけ前までの跡を描くか", Min=0.01, Max=60, Step=0.01, ShowIf="kind=Particles&trail") float trailTime = 0.5f;
    RM_PROPERTY(Edit, Label="トレイルの点の数", Tooltip="多いほどなめらか (GPU のメモリ: 粒の数 × 点の数 × 16 バイト)", Min=2, Max=64, ShowIf="kind=Particles&trail") int trailPoints = 12;
    RM_PROPERTY(Edit, Label="トレイルの太さ", Tooltip="粒の大きさに掛けます。先へ行くほど細く・薄くなります", Min=0, Max=100, Step=0.05, ShowIf="kind=Particles&trail") float trailWidth = 1;
    // 線 (稲妻・ビーム)。
    RM_PROPERTY(Edit, Label="線の終わり", Tooltip="目標: 部品「パーティクル」の「線の目標」かスクリプトの SetTarget の所まで (無ければ向きと長さ)", ShowIf="kind=Lightning|Beam")
    LineAim aim = LineAim::Direction;
    RM_PROPERTY(Edit, Label="線の向き", Tooltip="エミッター (エンティティ) から見た向き。+Z が前", ShowIf="kind=Lightning|Beam") Vec3 lineDirection{0, 0, 1};
    RM_PROPERTY(Edit, Label="線の長さ (m)", Min=0, Max=100000, Step=0.1, ShowIf="kind=Lightning|Beam") float lineLength = 6;
    RM_PROPERTY(Edit, Label="物に当たると止まる", Tooltip="コライダーの形 (球・箱・カプセル・平面) に当たった所で線を止めます。始まりが中にある形 (自分のコライダー) は無視します", ShowIf="kind=Lightning|Beam")
    bool lineStops = true;
    RM_PROPERTY(Edit, Label="線の太さ (m)", Tooltip="光のにじみまで入れた太さ", Min=0, Max=1000, Step=0.01, ShowIf="kind=Lightning|Beam") float lineWidth = 0.3f;
    RM_PROPERTY(Edit, Label="芯の太さ (割合)", Tooltip="線の太さのうち、明るい芯の割合", Min=0, Max=1, Step=0.05, ShowIf="kind=Lightning|Beam") float lineCore = 0.25f;
    RM_PROPERTY(Edit, Label="光の色", ShowIf="kind=Lightning|Beam") Color lineColor{0.45f, 0.7f, 1, 1};
    RM_PROPERTY(Edit, Label="芯の色", ShowIf="kind=Lightning|Beam") Color lineCoreColor{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="ちらつき", Tooltip="太さと明るさがちらつく強さ (0: ちらつかない)", Min=0, Max=1, Step=0.05, ShowIf="kind=Lightning|Beam") float lineFlicker = 0.2f;
    RM_PROPERTY(Edit, Label="ぎざぎざ", Tooltip="折れ線が横へずれる大きさ (線の長さに対する割合)", Min=0, Max=1, Step=0.01, ShowIf="kind=Lightning") float boltJagged = 0.12f;
    RM_PROPERTY(Edit, Label="折れる細かさ", Tooltip="折れ線を半分に分ける回数 (5 で 32 本)", Min=1, Max=8, ShowIf="kind=Lightning") int boltDetail = 5;
    RM_PROPERTY(Edit, Label="枝の数", Min=0, Max=32, ShowIf="kind=Lightning") int boltBranches = 3;
    RM_PROPERTY(Edit, Label="形が変わる間隔 (秒)", Tooltip="この間ごとに新しい折れ線にします", Min=0.01, Max=10, Step=0.01, ShowIf="kind=Lightning") float boltInterval = 0.08f;
    RM_PROPERTY(Label="モジュール") std::vector<ParticleModule> modules;  // 上から順に動かす (パーティクルタブで見せて編集する)
};

inline bool IsLine(const ParticleEmitter& e) { return e.kind != EmitterKind::Particles; }
// 子が粒の知らせ (生まれた・消えた・当たった) から出す。
inline bool FromParentEvents(const ParticleEmitter& e) {
    return e.kind == EmitterKind::Particles &&
           (e.trigger == SpawnTrigger::ParentBirth || e.trigger == SpawnTrigger::ParentDeath || e.trigger == SpawnTrigger::ParentHit);
}

RM_STRUCT(Label="エフェクト")
struct ParticleEffect {
    RM_PROPERTY(Label="エミッター") std::vector<ParticleEmitter> emitters;
};

// 親の名前を持つエミッターの番号 (自分は除く。無い・名前が空・自分: -1。同じ名前が 2 つなら前のもの)。
int ParentIndex(const ParticleEffect& effect, size_t child);
// エミッター `index` の名前を `name` にして、それを親に挙げていた子の名前もそろえる (パーティクルのタブ)。
void RenameEmitter(ParticleEffect& effect, size_t index, const std::string& name);

// ファイル全体 (エフェクトの周りの種類と形式: ReadEffect / WriteEffect が読み書くもの)。
RM_STRUCT(Label="エフェクトのファイル")
struct EffectFile {
    RM_PROPERTY() std::string kind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Label="エフェクト") ParticleEffect effect;
};

// 新しいエフェクトの初期状態: やわらかく上る光のエミッター 1 つ (形: 円すい、はじめの値、力、
// 色の変わり方、大きさの変わり方)。
ParticleEffect NewEffect();

// ファイル (.rmparticle): {"kind": "rm_engine.particle_effect", "format": 1, "effect": {...}}。
inline constexpr char kEffectExtension[] = ".rmparticle";
inline constexpr char kEffectKind[] = "rm_engine.particle_effect";
// エフェクトでなければ nullopt (と *error に日本語)。この版が知らないキーは `unknowns` に入れる
// (WriteEffect が書き戻す: 憲法 6)。
std::optional<ParticleEffect> ReadEffect(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteEffect(const ParticleEffect& effect, const reflect::Unknowns* unknowns = nullptr);

}  // namespace rm::particles
