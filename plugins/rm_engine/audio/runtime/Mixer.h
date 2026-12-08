#pragma once
// 音 - ミキサー (docs/AUDIO_MIXER.md 2 章): バスの木と、バスごとの効果の並び。データの定義はここ 1 か所
// (憲法 1)。ファイル .rmmixer ({"kind": "rm_engine.audio_mixer", "format": 1, "mixer": {...}}) に保存し、
// ゲームの設定の「ミキサー」で選ぶ (空: DefaultMixer)。作曲のソフトも同じ形を使う。
//
//   バス     名前・音量 (フェーダー)・親 (空: 一番上の「全体」へ)・消音・効果の並び。id は作ったときに決め、変えない
//            (音源・スクリプト・ほかの効果 (ダッキングの鍵) は id で指す)
//   効果     種類の id (Effect.h の EffectKind。組み込みは "eq" "highpass" ...) と、使うか、値 (名前ごと)。
//            ここに無い値は種類の初期値。知らない種類は飛ばす (音はそのまま通る) が、書き戻す
//
// 一番上のバス (id "master") はいつもある。読んだ木がめぐっている・親が無い: そのバスは「全体」へつなぐ。

#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/audio/runtime/Effect.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::audio {

inline constexpr char kMixerKind[] = "rm_engine.audio_mixer";
inline constexpr std::string_view kMasterBusId = "master";
inline constexpr std::string_view kMusicBusId = "music";      // 既定の BGM の行き先
inline constexpr std::string_view kEffectsBusId = "effects";  // 既定の効果音の行き先

RM_STRUCT(Label="効果の値")
struct EffectValue {
    RM_PROPERTY() std::string name;  // EffectParam::name
    RM_PROPERTY() float value = 0;
    RM_PROPERTY() std::string text;  // 文字の値 (EffectParamType::Bus: バスの id)
};

RM_STRUCT(Label="効果")
struct EffectSlot {
    RM_PROPERTY() std::string kind;  // EffectKind::id
    RM_PROPERTY(Edit, Label="使う", Tooltip="外すと、この効果を飛ばします (音はそのまま通ります)") bool enabled = true;
    RM_PROPERTY() std::vector<EffectValue> values;
};

RM_STRUCT(Label="バス")
struct MixerBus {
    RM_PROPERTY() std::string id;
    RM_PROPERTY(Edit, Label="名前") std::string name;
    RM_PROPERTY() std::string parent;  // 親のバスの id。空: 全体 (一番上のバス自身は空)
    RM_PROPERTY(Edit, Label="音量 (dB)", Tooltip="このバスを通る音の大きさ。0 dB がそのまま、-6 dB で約半分", Min=-80, Max=12, Step=0.1) float volumeDb = 0;
    RM_PROPERTY(Edit, Label="消音", Tooltip="このバス (と子のバス) の音を出しません") bool mute = false;
    RM_PROPERTY() std::vector<EffectSlot> effects;  // 上から順に掛ける (ミキサーのパネルで編集する)
};

// --- スナップショット (docs/AUDIO_MIXER.md 8 章。段階 ②) ---
// ミキサーの状態を名前で覚えた物 (「水中」「ポーズ」…)。覚えるのは変えた値だけ (上書き)。覚えていない値は元のミキサーの
// まま。スクリプトが切り替え (フェード)、音の環境 (ゾーン) とスクリプトが重みで重ねる (ApplySnapshots)。
RM_ENUM(Label="覚える値")
enum class SnapshotTarget {
    RM_ITEM(Label="音量") Volume,           // バスの音量 (dB)
    RM_ITEM(Label="消音") Mute,             // バスの消音 (value 0 / 1)
    RM_ITEM(Label="効果の使う") EffectEnabled,  // slot 番目の効果の使う (value 0 / 1)
    RM_ITEM(Label="効果の値") EffectValue,  // slot 番目の効果の欄 name
};

RM_STRUCT(Label="スナップショットの値")
struct SnapshotValue {
    RM_PROPERTY() std::string bus;  // バスの id
    RM_PROPERTY() SnapshotTarget target = SnapshotTarget::Volume;
    RM_PROPERTY() int slot = -1;     // 効果の番号 (効果の使う・効果の値)
    RM_PROPERTY() std::string kind;  // その番号の効果の種類 (並びが変わって別の効果になったら掛けない)
    RM_PROPERTY() std::string name;  // 効果の欄 (EffectParam::name。効果の値だけ)
    RM_PROPERTY() float value = 0;
};

RM_STRUCT(Label="スナップショット")
struct MixerSnapshot {
    RM_PROPERTY() std::string id;  // 作ったときに決め、変えない (スクリプト・音の環境は id か名前で指す)
    RM_PROPERTY(Edit, Label="名前") std::string name;
    RM_PROPERTY(Edit, Label="切り替えの秒数", Tooltip="スクリプトで秒数を決めずに切り替えたときのフェード", Min=0, Max=30, Step=0.05) float fade = 0.5f;
    RM_PROPERTY() std::vector<SnapshotValue> values;
};

RM_STRUCT(Label="ミキサー")
struct Mixer {
    RM_PROPERTY() std::vector<MixerBus> buses;
    RM_PROPERTY() std::vector<MixerSnapshot> snapshots;  // 段階 ② (無いファイルは空のまま読める)
};

RM_STRUCT(Label="ミキサーのファイル")
struct MixerFile {
    RM_PROPERTY() std::string kind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY() Mixer mixer;
};

// 既定のミキサー: 全体 (master) の下に BGM (music) と 効果音 (effects)。効果なし。
Mixer DefaultMixer();
// 読んだ物を使える形に: 全体が無ければ足す、id の重なり・空の id を直す、親が無い / めぐるバスは全体へ。
// スナップショットの空の id・重なった id も直す (名前が空: id を名前に)。
void RepairMixer(Mixer& mixer);
// id のバス (無い: null)。
const MixerBus* FindBus(const Mixer& mixer, std::string_view id);
// 新しいバスの id ("bus_1"、"bus_2" … まだ使っていないもの)。
std::string NewBusId(const Mixer& mixer);

// スナップショット: id か名前で探す (id を先に見る。無い: null)。新しい id ("snapshot_1" …)。
const MixerSnapshot* FindSnapshot(const Mixer& mixer, std::string_view idOrName);
std::string NewSnapshotId(const Mixer& mixer);
// 覚えている値 (無い: null)。target が Volume / Mute なら slot・name は見ない。
const SnapshotValue* FindSnapshotValue(const MixerSnapshot& snapshot, std::string_view bus, SnapshotTarget target, int slot = -1,
                                       std::string_view name = {});
// 重ねる 1 枚: スナップショットの id と重み (0..1)。
struct SnapshotLayer {
    std::string id;
    float weight = 0;
    bool operator==(const SnapshotLayer&) const = default;
};
// `base` に `layers` を順に重ねたミキサー (後の物が上)。値ごとに 今の値 → スナップショットの値 を重みで混ぜる:
// 音量 (dB)・効果の値は直線で、消音・効果の使うは重み 0.5 以上で切り替わる。無いスナップショット・無いバス・
// 種類の違う効果の値は飛ばす。重み 0 以下の層は飛ばす。形 (バス・効果の並び) は変えない (MixGraph::Update で済む)。
// 効果の欄がミキサーにまだ無い (初期値のまま): `lookup` の種類の初期値から混ぜる (null: 組み込みの種類だけ)。
Mixer ApplySnapshots(const Mixer& base, std::span<const SnapshotLayer> layers, const EffectLookup* lookup = nullptr);

// .rmmixer を読む / 書く。知らないキーは `unknowns` に取っておき書き戻す (憲法 6)。読んだ物は RepairMixer 済み。
std::optional<Mixer> ReadMixer(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteMixer(const Mixer& mixer, const reflect::Unknowns* unknowns = nullptr);

// dB ↔ 倍率 (-80 dB 以下は 0)。
float DbToGain(float db);
float GainToDb(float gain);

}  // namespace rm::audio
