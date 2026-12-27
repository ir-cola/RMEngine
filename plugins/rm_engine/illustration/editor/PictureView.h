#pragma once
// イラスト - 絵 (.rmillust) のプレビュー (editor/assets/AssetView.h): 見えているレイヤーを全部重ねた 1 枚。

#include "editor/plugin/Software.h"
#include "rm_engine/illustration/editor/Picture.h"

struct IWICImagingFactory;

namespace rm::illustration {

// PNG のバイト列 → ラスター (Picture.h の DecodePng)。`wic` を作った糸で使う。
DecodePng PngDecoder(IWICImagingFactory* wic);

void RegisterPictureView(editor::PluginRegistry& registry);

}  // namespace rm::illustration
