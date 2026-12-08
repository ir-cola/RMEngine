#pragma once
// 音 - エディターの部分: アセット パネルで聴く音 (核の editor::kAssetPreviewPoint)。
//
//   describe   "0:12.5 ・ 44100 Hz ステレオ ・ Ogg Vorbis" - 専用のスレッドで読む (ファイルと
//              更新時刻ごとに 1 回): それまでパネルは "長さを調べています…" と出す
//   play       ファイルを取り込みの設定 (音量・ループの点 - プレビューがループするのは
//              ループの点が設定されているときだけ) つきで、専用の AudioEngine (ゲームのものではない) で鳴らす
// RegisterEditor はミキサーのファイルの種類 (.rmmixer: MixerFileType.h) も出す。
//
// プレビューのエンジンは、ミキサーのパネルの「立体音響の試し聞き」(HrtfPreview.h) も使う (エディターの音は 1 つ:
// 片方を鳴らすと、もう片方は止まる)。ゲームの音 (Play) とは別のエンジン。

#include "editor/plugin/Software.h"

#include <filesystem>
#include <optional>

namespace rm::audio {

class AudioEngine;
struct SoundSource;

void RegisterEditor(editor::PluginRegistry& registry);

// エディターの音の試しのエンジン (初めて使うときに作る: 音を一度も試さないエディターは装置を開かない)。
AudioEngine& PreviewEngine();
// そのエンジンの時間を、前に進めたときからの経過だけ進める (終わった声を手放す・立体音響を選ぶ。1 フレームに何回呼んでも
// よい)。エンジンの知らせ (読めない音 …) はコンソールへ。まだ作っていない: 何もしない。
void StepPreviewEngine();
// ファイル `file` を、その取り込みの設定 (.meta) つきの鳴らす音に。読めない: nullopt (コンソールに出す)。`loops`: 取り込みの
// 設定にループの点がある。
std::optional<SoundSource> PreviewSoundOf(const std::filesystem::path& file, bool* loops = nullptr);

}  // namespace rm::audio
