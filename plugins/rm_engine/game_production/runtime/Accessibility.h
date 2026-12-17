#pragma once
// アクセシビリティ (docs/ACCESSIBILITY.md): 遊ぶ人が変えられる値 (AccessibilityOptions) と、作る人が決める既定の値・見せる項目
// (AccessibilitySettings = ゲームの設定の「アクセシビリティ」)。
//
// 効かせるのはプラグイン「アクセシビリティ」(rm_engine/accessibility) とそのつなぎ。ここに型を置くのは、ゲームの設定
// (GameSettings::accessibility) が持つため (音量・言語・デバッグコンソールと同じく、ゲーム全体の設定はゲーム制作が持つ)。
// プラグインが入っていないゲームは、この値を何にも使わない (揺れや音量はそのまま)。
//
// 遊ぶ人が変えた値は、セーブの所の options.json の組 "accessibility" (PlayerOptions.h)。

#include "core/reflect/Reflect.h"

namespace rm::game_production {

// 遊ぶ人の値。割合は 0..100 (%)。
RM_STRUCT(Label="アクセシビリティ")
struct AccessibilityOptions {
    RM_PROPERTY(Edit, Label="画面の揺れ", Min=0, Max=100, Step=1, Tooltip="カメラの揺れ (rm::Camera::Shake・rm::Camera2D::Shake) の強さ (%)。100: 作ったまま、0: 揺らさない")
    float shake = 100;
    RM_PROPERTY(Edit, Label="動きを減らす", Tooltip="動きのブレと被写界深度を切り、UI の出る・消える動きを短くします")
    bool reduceMotion = false;
    RM_PROPERTY(Edit, Label="音量 (全体)", Min=0, Max=100, Step=1, Tooltip="ゲームの音すべての大きさ (%)。ゲームの設定の音量に掛けます")
    float volumeMaster = 100;
    RM_PROPERTY(Edit, Label="音量 (BGM)", Min=0, Max=100, Step=1, Tooltip="BGM の大きさ (%)")
    float volumeMusic = 100;
    RM_PROPERTY(Edit, Label="音量 (効果音)", Min=0, Max=100, Step=1, Tooltip="BGM でない音の大きさ (%)")
    float volumeEffects = 100;
};

// 遊ぶ人に見せる (変えてよい) 項目。見せない項目は、遊ぶ人のファイルに値があってもゲームの既定の値を使う。
RM_STRUCT(Label="遊ぶ人に見せる項目")
struct AccessibilityShown {
    RM_PROPERTY(Edit, Label="画面の揺れ") bool shake = true;
    RM_PROPERTY(Edit, Label="動きを減らす") bool reduceMotion = true;
    RM_PROPERTY(Edit, Label="音量") bool volume = true;
};

RM_STRUCT(Label="アクセシビリティ")
struct AccessibilitySettings {
    RM_PROPERTY(Edit, Label="既定の値", Tooltip="遊ぶ人がまだ変えていないときの値")
    AccessibilityOptions defaults;
    RM_PROPERTY(Edit, Label="遊ぶ人に見せる項目", Tooltip="遊ぶ人が設定の画面 (とスクリプトの rm::Options) で変えてよい項目")
    AccessibilityShown shown;
};

}  // namespace rm::game_production
