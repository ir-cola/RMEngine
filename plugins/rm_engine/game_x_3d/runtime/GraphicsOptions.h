#pragma once
// 3D のゲーム - 遊ぶ人の設定の「画質」の組 (options.json の "graphics"。docs/LOD.md 2-d・ACCESSIBILITY.md 2-a) と、
// 自動の LOD の全体の細かさ (space3d::RenderFrame::lodBias) を決める式。式はここ 1 か所 (書き出したゲーム・エディターのゲームビュー)。

#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/GameSettings.h"

#include <cstdint>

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
    RM_PROPERTY(Edit, Label="草の量", Tooltip="地形の草の葉の数 (草の重さは葉の数で決まります)。高: 減らさない・中: 10 m より先は半分、30 m より先は 4 分の 1・低: 10 m より先は 4 分の 1、30 m より先は 8 分の 1 (減らした分は葉を太くします。ゲームの設定の「遊ぶ人に画質を選ばせる」がオンで、地形の部品の「遠くの草の葉を減らす」がオンのときに使う)")
    GraphicsQuality grass = GraphicsQuality::Middle;
    RM_PROPERTY(Edit, Label="描く細かさ (%)", Min=50, Max=100, Tooltip="3D の絵を画面の縦横の何 % の大きさで描いて引き伸ばすか (ゲーム UI と 2D は画面の大きさのまま)")
    int renderScale = 100;
};

inline constexpr char kGraphicsOptionGroup[] = "graphics";  // options.json のキー

// 画質ごとの細かさ (低 0.5・中 1・高 2)。
float QualityDetail(GraphicsQuality q);
// 遊ぶ人がまだ選んでいないときの画質: ゲームの設定の細かさに一番近い物 (低 0.5・中 1・高 2)。
GraphicsOptions GraphicsDefaultsOf(const game_production::GraphicsSettings& settings);
// 全体の細かさ: 作る人が「遊ぶ人に画質を選ばせる」にしていれば遊ぶ人の画質 (選んでいなければ GraphicsDefaultsOf) の物。
// でなければゲームの設定の細かさ。`options`: 遊ぶ人の設定 (null: 読んでいない → ゲームの設定の細かさ)。
float LodBiasOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options);
// 地形の草の量 (docs/FIX_LIST.md 5-f): 作る人が「遊ぶ人に画質を選ばせる」にしていれば遊ぶ人の「草の量」(選んでいなければ中)。
// でなければ中。`options`: 遊ぶ人の設定 (null: 読んでいない → 中)。
GraphicsQuality GrassOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options);
// 描く細かさ (%。50〜100): 遊ぶ人の物 (選んでいなければゲームの設定)。ウィンドウの大きさと同じ扱いで、「遊ぶ人に画質を選ばせる」が
// オフでも効く。`options`: 遊ぶ人の設定 (null: 読んでいない → ゲームの設定)。
int RenderScaleOf(const game_production::GraphicsSettings& settings, const game_production::PlayerOptions* options);
// 画面の `pixels` ピクセルを、その細かさで描くときのピクセル (1 以上)。
uint32_t ScaledPixels(uint32_t pixels, int percent);

}  // namespace rm::game_x_3d
