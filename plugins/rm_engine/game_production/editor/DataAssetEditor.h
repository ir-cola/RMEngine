#pragma once
// データのアセット (.rmdata。runtime/DataAssets.h) のエディター: アセットのパネルの「作成 ▸ データ ▸ (スクリプトの型)」と、選んだときの
// インスペクター (その型の欄。変えると Undo に積み、編集が終わるとファイルに書く)。型はスクリプトの DLL のもの (GameSoftware が
// SetDataTypeSource で渡す)。DLL の型の物を持つので、DLL を外す前に ForgetDataEdits を呼ぶ。

#include "core/reflect/Reflect.h"

#include <string>

namespace rm::editor {
class PluginRegistry;
}

namespace rm::game_production {

class ScriptModule;

// アセットのパネルが読むファイルの形 (中身の欄は自前のブロックで出すので、ここは型の名前だけ)。
RM_STRUCT(Label="データ")
struct DataAssetFile {
    RM_PROPERTY(Label="型") std::string type;
};

// データの型を出すモジュール (null: なし)。変えると、インスペクターが持つ値を読み直す。
void SetDataTypeSource(const ScriptModule* module);
// インスペクターが持つデータの値を全部消す (スクリプトの DLL を外す前)。
void ForgetDataEdits();
void RegisterDataAssetEditor(editor::PluginRegistry& registry);

}  // namespace rm::game_production
