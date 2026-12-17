#pragma once
// 3D のゲーム - 遊ぶ人の設定の「画質」の組 (options.json の "graphics"。docs/LOD.md 2-d・ACCESSIBILITY.md 2-a) と、
// 自動の LOD の全体の細かさ (space3d::RenderFrame::lodBias) を決める式。式はここ 1 か所 (書き出したゲーム・エディターのゲームビュー)。

#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/GameSettings.h"

namespace rm::game_production {
class PlayerOptions;
}

namespace rm::game_x_3d {

RM_ENUM(Label="画質")
enum class GraphicsQuality {
    RM_ITEM(Label="低") Low,
    RM_ITEM(Label="中") Middle,
    RM_ITEM(Label="高") High,
};

RM_STRUCT(Label="画質")
struct GraphicsOptions {
    RM_PROPERTY(Edit, Label="画質", Tooltip="遠くのモデルを粗くする細かさ。低: 0.5・中: 1・高: 2 (ゲームの設定の「遊ぶ人に画質を選ばせる」がオンのときに使う)")
    GraphicsQuality quality = GraphicsQuality::Middle;
};

inline constexpr char kGraphicsOptionGroup[] = "graphics";  // options.json のキー

// 画質ごとの細かさ (低 0.5・中 1・高 2)。
float QualityDetail(GraphicsQuality q);
// 遊ぶ人がまだ選んでいないときの画質: ゲームの設定の細かさに一番近い物 (低 0.5・中 1・高 2)。
GraphicsOptions GraphicsDefaultsOf(const game_production::GraphicsSettings& settings);
// 全体の細かさ: 作る人が「遊ぶ人に画質を選ばせる」にしていれば遊ぶ人の画質 (選んでいなければ GraphicsDefaultsOf) の物。
// でなければゲームの設定の細かさ。`options`: 遊ぶ人の設定 (null: 読んでいない → ゲームの設定の細かさ)。
float LodBiasOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options);

}  // namespace rm::game_x_3d
