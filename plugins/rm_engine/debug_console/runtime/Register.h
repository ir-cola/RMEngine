#pragma once
// デバッグコンソールのランタイムの部分 (plugins/RuntimePlugins.cpp に並べる): サービス・スクリプトの部分 (docs/DEBUG_CONSOLE.md)。
// 画面への描画は ConsoleDraw.h (ゲーム用は Register.cpp の RegisterForGame で、エディター用は editor/Connector.cpp で登録する)。
// 書き出したゲームに入るのは、書き出しの「デバッグコンソールを入れる」をオンにしたときだけ (editor/Connector.cpp の ExportInclude)。

#include "core/RuntimeRegistry.h"

namespace rm::debug_console {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::debug_console
