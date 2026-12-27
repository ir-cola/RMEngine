// プラグインを 1 つも組み込まない exe の一覧 (配布用のエディター: /p:RmEditorOnly=true)。
// ふつうのビルドは、代わりに plugins/BuiltinPlugins.cpp と plugins/RuntimePlugins.cpp を使う。

#include "core/RuntimeRegistry.h"
#include "editor/plugin/Software.h"

namespace rm {

std::span<const RuntimePlugin> RuntimePlugins() { return {}; }

namespace editor {

std::span<const BuiltinPlugin> BuiltinPlugins() { return {}; }

}  // namespace editor
}  // namespace rm
