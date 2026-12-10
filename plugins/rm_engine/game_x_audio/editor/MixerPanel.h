#pragma once
// ゲーム制作 × 音 - ミキサーのパネル (docs/AUDIO_MIXER.md 5 章)。ゲーム制作のパネル (ViewPanelInfo: シーンとゲームの
// 隣のタブ)。ゲームの設定の「ミキサー」(.rmmixer) を開く (空: 「ミキサーを作る」で Assets/Audio に作って選ぶ)。
//
//   ┌ ミキサー.rmmixer                                  [◀] [▶] [＋ バス] ┐
//   │ スナップショット [水中 ▾] [＋] [⋯] 切り替えの秒数 [0.5] ☐ 試し聞き  ゲーム: … │
//   │ ┌───────┐┌ ↳ 全体 ┐┌ ↳ 全体 ┐                                       │
//   │ │ 全体  ││  BGM   ││ 効果音 │   列 = バス (木の順: 親の後にその子)    │
//   │ │ +0.0  ││ -6.0   ││ +0.0   │   dB (打って変えられる)                 │
//   │ │ ─┃▐   ││ ─┃▐    ││ ─┃▐    │   縦のフェーダーとメーター (Play 中)    │
//   │ │[消音] ││[消音]  ││[消音]  │                                         │
//   ├ 効果 ・ BGM                                              [＋ 効果] ┤
//   │ ☑ イコライザー                                          ↑ ↓ ×     │
//   │     低い音の周波数      ────●─────────  [ 120 ] Hz                   │
//
// フェーダー: 上下にドラッグ (Shift で細かく)・0 dB で少し止まる・ダブルクリックで 0 dB。列の右クリック: 名前を変える・
// 子のバスを足す・親を変える・消す (全体は消せない。子は消したバスの親へ)。
// 編集は全部、ミキサーのファイルへの Undo の 1 件 (editor::AssetContentCommand → SoftwareHost::SetAssetContent。
// つまみを押してから離すまで・欄に打つ間が 1 件)。ファイルへは編集が終わったとき (ボタンを離した・入力が済んだ) に
// エディターが書く (Ctrl+S でも)。
//
// Play 中: エンジン (AudioService) はミキサーをファイル (PlayHost::asset) から読む。パネルはミキサーが変わるたびに
// (編集・Undo・Redo) MixerPlayLink::apply で動いているゲームの音へすぐ渡し (ドラッグ中もすぐ聞こえる)、メーターは
// MixerPlayLink::levels から読む。どちらも Connector.cpp で AudioService につなぐ (無い間: メーターは空、変化は
// ファイルに書かれてから)。
//
// スナップショット (docs/AUDIO_MIXER.md 8 章): 上の帯で選ぶ (なし = 元のミキサーを編集)。選んでいる間は重み 1 で重ねた
// 値を見せ、フェーダー・消音・効果の使う・効果の値の編集はそのスナップショットに覚える (覚えた値には印。右クリック
// 「覚えた値を外す」)。バス・効果の足し引き・並べ替え・名前・鍵のバスは元のミキサーへ。選んだスナップショットは
// パネルごとに覚える (ファイルには入れない)。「試し聞き」: Play 中、選んだスナップショットを重み 1 で聞く。
//
// 立体音響の試し聞き (docs/AUDIO_MIXER.md 9 章): 上の帯のボタンで、パネルの一番下に audio::HrtfPreview (audio/editor/
// HrtfPreview.h) を開く。Play しなくてもエディターの音で鳴る。Play が始まる・閉じる・パネルが無くなると止まる。

#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rm::game_x_audio {

// Play 中のゲームの音とパネルのつなぎ (どれも null 可)。
struct MixerPlayLink {
    // Play 中の、バスごとの今の大きさ (バスの id と、直前のブロックのピーク。倍率: 1 = 0 dB)。`out` を埋めて true。
    // 分からない (Play 中でない・音のサービスが無い): false。
    bool (*levels)(std::vector<std::pair<std::string, float>>& out) = nullptr;
    // パネルの (編集・Undo で変わった) ミキサーを、Play 中の音へすぐ渡す (値だけの変化は木を作り直さない)。
    // Play 中でなければ何もしない。
    void (*apply)(const audio::Mixer& mixer) = nullptr;
    // 試し聞き (段階 ②): スナップショット `id` を重み 1 で一番上に掛けて聞く (空: やめる)。Play 中でなければ何もしない。
    void (*preview)(std::string_view id) = nullptr;
    // Play 中のゲームが今掛けているスナップショットの層 (重ねる順) を `out` に。分からない (Play 中でない): false。
    bool (*layers)(std::vector<audio::SnapshotLayer>& out) = nullptr;
    // Play 中の、バス `busId` の `slot` 番目の効果の見せる値 (Effect::Readout。オートチューンの測った高さ)。
    // 入れた数 (分からない・無い: 0)。
    int (*readout)(std::string_view busId, int slot, std::span<float> out) = nullptr;
};
void SetMixerPlayLink(const MixerPlayLink& link);

std::unique_ptr<game_production::SceneView> CreateMixerPanel();

// 今のミキサー = ゲームの設定の「ミキサー」(ミキサーのパネルが描くたびに覚える。まだ分からない: 最後に保存した
// プロジェクトのもの。読めない・無い: 既定のミキサー)。中身が変わったときだけ読み直す。インスペクターの選びが使う。
const audio::Mixer& CurrentMixer(editor::SoftwareHost& host);

// 音源のインスペクターの段 (ComponentLook::panel):「バス」(AudioSource::mixerBus) を今のミキサーのバスから選ぶ。
// 今のミキサー = ゲームの設定の「ミキサー」(ミキサーのパネルが描くたびに覚える。まだ分からない: 既定のミキサー)。
float SourceBusPanelHeight(ui::Context& c, float width);
void DrawSourceBusPanel(ui::Context& c, const ui::Rect& r, const game_production::ComponentPanelHost& host, int entity);

}  // namespace rm::game_x_audio
