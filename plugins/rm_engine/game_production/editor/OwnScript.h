#pragma once
// テンプレートのスクリプト (プラグインに一緒にコンパイルしたもの: 簡易移動・簡易カメラ ...) を
// 「自分のスクリプトにする」 (docs/NEXT_DESIGN.md 6-c)。ここは純粋な計算だけ (テストする):
//
//   名前を調べる ── CheckOwnScriptName
//   中身を写す   ── OwnScriptText (テンプレートの .h / .cpp → Assets/Scripts/<名前>.h / .cpp)
//                    テンプレートの注意書き (RM-TEMPLATE-BEGIN 〜 END) → 「どのテンプレートの何版から写したか」
//                    namespace rm::easy_controls { … } を外す (自分のスクリプトはふつう名前空間の外)
//                    型の名前 EasyMove (と EasyMoveXxx) → 新しい名前、RM_SCRIPT の Label → 新しい名前
//   部品を替える ── RetypeComponents (値は欄の名前で引き継ぐ。Undo はエディターが 1 つにまとめる)
//
// ファイルを書く・ビルドする・置き換えるのはエディター (GameSoftware) の仕事。

#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <span>
#include <string>
#include <string_view>

namespace rm::game_production {

// 「自分のスクリプトにする…」の欄 (インスペクターに出す。Undo しない一時の入力)。
RM_ENUM()
enum class OwnScriptScope {
    RM_ITEM(Label="この物だけ") ThisEntity,
    RM_ITEM(Label="このシーンの全部") WholeScene,
};

RM_STRUCT(Label="自分のスクリプトにする")
struct OwnScriptForm {
    RM_PROPERTY(Edit, Label="新しいスクリプトの名前", Tooltip="Assets/Scripts に <名前>.h と <名前>.cpp を作ります。英字・数字・_ だけ (先頭は英字か _)") std::string name;
    RM_PROPERTY(Edit, Label="置き換える部品", Tooltip="テンプレートの部品を、写した自分のスクリプトに置き換える範囲 (値は引き継ぎます)") OwnScriptScope scope = OwnScriptScope::ThisEntity;
};

// "rm::easy_controls::EasyMove" → "EasyMove"、"rm::easy_controls"。名前空間が無ければ空。
std::string_view ShortTypeName(std::string_view type);
std::string_view TypeNamespace(std::string_view type);

enum class OwnNameError { None, Empty, TooLong, NotIdentifier, Keyword, Taken };
// `taken`: 使えない名前 (今ある部品の型の名前・Assets/Scripts のファイルの名前 ...。大文字と小文字は区別しない:
// Windows のファイル名と同じ)。
OwnNameError CheckOwnScriptName(std::string_view name, std::span<const std::string> taken);
std::string OwnNameErrorText(OwnNameError e);  // 画面の言語で (None: 空)

// どこから写したか (写したものの先頭のコメントに書く)。
struct TemplateOrigin {
    std::string type;     // "rm::easy_controls::EasyMove"
    std::string plugin;   // "rm_engine/easy_controls_x_3d"
    std::string version;  // テンプレートの版 (BuiltinScriptsInfo::version)
};
// テンプレートのファイル (.h / .cpp) の中身を、自分のスクリプト `newName` の中身に。
std::string OwnScriptText(std::string_view text, std::string_view newName, const TemplateOrigin& origin);

// エンティティ `ids` の型 `from` の部品をすべて型 `to` に (値は欄の名前で引き継ぐ: Scene::LoadComponent)。
// Prefab から来た物は飛ばす (Prefab のファイルは変えない): その数を *skippedPrefab に。替えた数を返す。
size_t RetypeComponents(Scene& scene, std::span<const int> ids, std::string_view from, std::string_view to,
                        reflect::Warnings* warnings, size_t* skippedPrefab = nullptr);

}  // namespace rm::game_production
