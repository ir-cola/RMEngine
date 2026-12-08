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

#include <optional>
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

RM_STRUCT(Label="ミキサー")
struct Mixer {
    RM_PROPERTY() std::vector<MixerBus> buses;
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
void RepairMixer(Mixer& mixer);
// id のバス (無い: null)。
const MixerBus* FindBus(const Mixer& mixer, std::string_view id);
// 新しいバスの id ("bus_1"、"bus_2" … まだ使っていないもの)。
std::string NewBusId(const Mixer& mixer);

// .rmmixer を読む / 書く。知らないキーは `unknowns` に取っておき書き戻す (憲法 6)。読んだ物は RepairMixer 済み。
std::optional<Mixer> ReadMixer(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns = nullptr);
std::string WriteMixer(const Mixer& mixer, const reflect::Unknowns* unknowns = nullptr);

// dB ↔ 倍率 (-80 dB 以下は 0)。
float DbToGain(float db);
float GainToDb(float gain);

}  // namespace rm::audio
