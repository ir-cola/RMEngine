#pragma once
// ゲームの設定の、プラグインが足した欄 (GameSettingInfo: runtime/GameSettingParts.h) のエディター側: ふつうの欄の並びの代わりに、
// 自分で描く (物理の「当たる組み合わせ」の表)。設定を出すプラグインが、自分の RegisterEditor から足す。
//
//   static const game_production::GameSettingLook kTable{.type = &reflect::TypeOf<CollisionLayers>,
//       .tab = game_production::GameSettingTab::Scene, .height = &TableHeight, .draw = &DrawTable};
//   registry.Contribute(game_production::kGameSettingLookPoint, kTable);
//
// 見た目 (Look) のない欄は、「ゲーム設定」のタブに素朴に出る。見出し (型の Label) とたたむのはゲームの設定の窓が受け持つ。

#include "core/reflect/Data.h"
#include "ui/Context.h"

#include <functional>
#include <string>

namespace rm::game_production {

struct GameSettings;

// PluginRegistry の口: 中身は GameSettingLook (static)。
inline constexpr char kGameSettingLookPoint[] = "rm_engine.game_production.game_setting_look";

// どのタブに出すか (ゲームの設定の窓。番号はタブの並び)。
enum class GameSettingTab { Game = 0, Scene = 1 };

struct GameSettingDrawHost {
    const GameSettings* settings = nullptr;
    const void* value = nullptr;  // この欄 (type の型) の今の値。書き込まない: 変えるのは edit で
    // 値を変える: `change` にこの欄の写しが渡る。変わったフィールドごとに Undo の 1 件 (`label`: UTF-8、日本語)。Play 中はすぐ
    // 変わり、■ で戻る (ほかのゲームの設定と同じ)。
    std::function<void(std::string label, const std::function<void(void* value)>& change)> edit;
};

struct GameSettingLook {
    const reflect::TypeDesc& (*type)();
    GameSettingTab tab = GameSettingTab::Game;
    float (*height)(ui::Context& c, const GameSettingDrawHost& host, float width) = nullptr;
    void (*draw)(ui::Context& c, const ui::Rect& r, const GameSettingDrawHost& host) = nullptr;
};

}  // namespace rm::game_production
