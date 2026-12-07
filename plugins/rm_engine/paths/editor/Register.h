#pragma once
// 道 のエディターの部分 (docs/PATH.md 6 章): 部品「道に沿って動く」のインスペクターの試し見 (つまみと ▶ / ■。PathPreview.cpp)。
// シーンビューの線と点のドラッグは、空間を知るつなぎ (道 × 3D・道 × 2D のエディターの部分) が持つ。

namespace rm::editor {
class PluginRegistry;
}

namespace rm::path {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::path
