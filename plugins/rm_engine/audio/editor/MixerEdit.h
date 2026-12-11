#pragma once
// 音 - ミキサーの編集の純粋な計算 (docs/AUDIO_MIXER.md 5 章)。ゲーム制作のミキサーのパネルが使い、作曲のソフトの
// ミキサーも同じものを使う。画面もファイルも知らない (テスト: tests/TestMixerEditor.cpp)。
//
//   列の並び     バスの木を、親の後にその子 (同じ親の中はファイルの順) の順に並べる (パネルの列)
//   バスの形     足す・親を変える (めぐる親は選べない)・消す (子は消したバスの親へ。そのバスを指す効果の値は空に)
//   フェーダー   dB (-80 .. +12) とつまみの位置 (0 .. 1) の行き来。0 dB の辺りを広く (よく使う所を細かく)
//   メーター     ピーク (すぐ上がり、ゆっくり下がる) と、少しの間残す最大の印
//   効果の値     欄の値 (無い: 種類の初期値)・書く・数の欄のつまみの位置 (周波数は対数)・「足す」メニューの分け方
//   スナップショット  足す・消す・見せる値 (重ねた物)・値を覚える / 外す・効果の並びが変わったときの番号合わせ (8 章)

#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/Mixer.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::audio {

// --- バスの木 ---------------------------------------------------------------------------------

// パネルの 1 列: mixer.buses の番号と、木の深さ (全体 0、その子 1 …)。
struct BusColumn {
    size_t index = 0;
    int depth = 0;
};
// 全部のバスを、親の後にその子の順 (深さ優先。同じ親の中はファイルの順) で。RepairMixer 済みのミキサーを渡す
// (全体が先頭・めぐらない)。どこにもつながらないバス (直していない物) は最後に深さ 1 で。
std::vector<BusColumn> BusColumns(const Mixer& mixer);
// バス `id` が `ancestor` 自身か、その下 (子・孫 …) にあるか。
bool IsBusUnder(const Mixer& mixer, std::string_view id, std::string_view ancestor);
// バス `id` の親にできるバスの id (列の順)。自分と自分の下は除く。全体 (親を持たない) には空。
std::vector<std::string> ParentCandidates(const Mixer& mixer, std::string_view id);
// `parent` の子に新しいバスを足し、その id を返す (`parent` が無い: 全体の子)。名前は `name`。
std::string AddBus(Mixer& mixer, std::string_view parent, std::string name);
// バス `id` の親を `parent` に。全体・無いバス・めぐる親 (自分か自分の下): false で何もしない。
bool SetBusParent(Mixer& mixer, std::string_view id, std::string_view parent);
// バス `id` を消す。子は消したバスの親へつなぎ直し、そのバスを指す効果の値 (EffectValue::text) は空にする。
// スナップショットのそのバスの覚えた値も外す。全体・無いバス: false で何もしない。
bool RemoveBus(Mixer& mixer, std::string_view id);
// まだ使っていない名前: `base`、なければ "base 2"、"base 3" …
std::string UniqueBusName(const Mixer& mixer, std::string_view base);

// --- フェーダー -----------------------------------------------------------------------------

inline constexpr float kFaderMinDb = -80.f;  // ここ以下は無音 (-∞)
inline constexpr float kFaderMaxDb = 12.f;
// dB -> つまみの位置 (0: -80 dB 以下、1: +12 dB)。表の点の間をまっすぐに (0 dB が 0.78)。
float FaderPosition(float db);
// つまみの位置 -> dB (0.1 dB に丸める)。FaderPosition の逆。
float FaderDb(float position);
// フェーダーの目盛りに出す dB (+12, +6, 0, -10, -20, -40, -60, -80)。
std::span<const float> FaderTicks();

// --- メーター -------------------------------------------------------------------------------

inline constexpr float kMeterFallDbPerSecond = 24.f;  // ピークの下がる速さ
inline constexpr float kMeterHoldSeconds = 1.f;       // 最大の印を残す長さ (その後はピークと同じ速さで下がる)

struct MeterState {
    float peakDb = kFaderMinDb;  // 今見せる大きさ
    float holdDb = kFaderMinDb;  // 残している最大
    float holdLeft = 0;          // 最大を残すあと何秒
};
// `dt` 秒たって、今の大きさが `peakDb` だった (それより大きければすぐそこへ、小さければ下がる)。
void StepMeter(MeterState& meter, float peakDb, float dt);

// --- 効果の値 -------------------------------------------------------------------------------

// 欄 `param` の今の値 (書いていない: 初期値)。範囲の外の値は範囲に収める。
float EffectValueOf(const EffectSlot& slot, const EffectParam& param);
// 欄 `param` の文字の値 (EffectParamType::Bus: バスの id。書いていない: 空)。
std::string EffectTextOf(const EffectSlot& slot, const EffectParam& param);
// 値を書く (無ければ足す)。数は欄の範囲と刻みに合わせる。
void SetEffectValue(EffectSlot& slot, const EffectParam& param, float value);
void SetEffectText(EffectSlot& slot, const EffectParam& param, std::string text);
// 欄の範囲に収めて、刻み (step > 0) に丸める。
float ClampParam(const EffectParam& param, float value);
// 数の欄の値 <-> つまみの位置 (0 .. 1)。logScale で min > 0 のときは対数 (周波数: 20 Hz と 200 Hz の間が
// 2 kHz と 20 kHz の間と同じ幅)。
float ParamPosition(const EffectParam& param, float value);
float ParamFromPosition(const EffectParam& param, float position);
// 種類 `kind` の新しい効果 (使う。値は書かない = 全部初期値)。
EffectSlot NewEffectSlot(const EffectKind& kind);
// バスの `i` 番目の効果を `by` (-1: 上へ、+1: 下へ) 動かす。動かせない: false。
bool MoveEffect(MixerBus& bus, size_t i, int by);

// 「効果を足す」メニューの分け方: フォルダ (EffectKind::folder。null: その他) ごとに、初めて出た順。その他は最後。
struct EffectMenuGroup {
    const wchar_t* folder = nullptr;  // text::TrKey (null: その他)
    std::vector<const EffectKind*> kinds;
};
std::vector<EffectMenuGroup> GroupEffects(std::span<const EffectKind* const> kinds);
// バス `bus` の `i` 番目の効果を消す / `by` 動かす。スナップショットの覚えた値の番号も合わせる (SnapshotsEffectRemoved /
// SnapshotsEffectsSwapped)。無い・動かせない: false。
bool RemoveEffect(Mixer& mixer, std::string_view bus, size_t i);
bool MoveEffectIn(Mixer& mixer, std::string_view bus, size_t i, int by);

// --- スナップショット (docs/AUDIO_MIXER.md 8 章。段階 ②) ---------------------------------------------
// パネルでスナップショットを選んでいる間は、見せる値 = 重み 1 で重ねた物 (ComposedMixer)、編集 = そのスナップショットに
// 覚える (RecordSnapshotValue)。バス・効果の足し引き・並べ替えは元のミキサーだけ (覚えた値の番号はここで合わせる)。

// id のスナップショット (書き換えられる。無い: null)。
MixerSnapshot* FindSnapshotMut(Mixer& mixer, std::string_view id);
// まだ使っていないスナップショットの名前: `base`、なければ "base 2"、"base 3" …
std::string UniqueSnapshotName(const Mixer& mixer, std::string_view base);
// 覚えた値の無いスナップショットを足し、その id (NewSnapshotId) を返す。
std::string AddSnapshot(Mixer& mixer, std::string name);
// 消す。無い: false。
bool RemoveSnapshot(Mixer& mixer, std::string_view id);
// パネルが見せるミキサー: `snapshot` が空・無い → `base` のまま。ある → ApplySnapshots(base, {{snapshot, 1}}, lookup)。
Mixer ComposedMixer(const Mixer& base, std::string_view snapshot, const EffectLookup* lookup = nullptr);
// 値を覚える: 同じ的 (FindSnapshotValue と同じ見分け方) があれば値 (と種類) を書き換え、無ければ足す。
// 効果の使う・効果の値は `slot` 番目の効果と、その種類 `kind` を覚える (並びが変わって別の効果になったら掛からない)。
void RecordSnapshotValue(MixerSnapshot& snapshot, std::string_view bus, SnapshotTarget target, float value, int slot = -1,
                         std::string_view kind = {}, std::string_view name = {});
// 覚えた値を外す (元のミキサーの値に戻る)。外した: true。
bool ForgetSnapshotValue(MixerSnapshot& snapshot, std::string_view bus, SnapshotTarget target, int slot = -1, std::string_view name = {});
// バス `bus` の効果 `slot` についての覚えた値 (使う・欄) を全部外す。外した数。
size_t ForgetSnapshotSlot(MixerSnapshot& snapshot, std::string_view bus, int slot);
// 効果の並びが変わった (全部のスナップショット): バス `bus` の効果 `index` を消した → それを指す覚えた値は外し、後ろの
// 番号を 1 つ詰める。`a` と `b` を入れ替えた → 番号も入れ替える。
void SnapshotsEffectRemoved(Mixer& mixer, std::string_view bus, int index);
void SnapshotsEffectsSwapped(Mixer& mixer, std::string_view bus, int a, int b);
// バス `bus` を消した: そのバスの覚えた値を外す (RemoveBus が呼ぶ)。
void SnapshotsBusRemoved(Mixer& mixer, std::string_view bus);

}  // namespace rm::audio
