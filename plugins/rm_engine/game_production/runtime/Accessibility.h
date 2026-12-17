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
#include "rm_engine/game_production/runtime/ScreenColor.h"

namespace rm::game_production {

// 遊ぶ人の値。割合は 0..100 (%)。
RM_STRUCT(Label="アクセシビリティ")
struct AccessibilityOptions {
    RM_PROPERTY(Edit, Label="画面の揺れ", Min=0, Max=100, Step=1, Tooltip="カメラの揺れ (rm::Camera::Shake・rm::Camera2D::Shake) の強さ (%)。100: 作ったまま、0: 揺らさない")
    float shake = 100;
    RM_PROPERTY(Edit, Label="動きを減らす", Tooltip="動きのブレと被写界深度を切り、UI の出る・消える動きを短くします")
    bool reduceMotion = false;
    RM_PROPERTY(Edit, Label="点滅・フラッシュ", Min=0, Max=100, Step=1, Tooltip="画面のフラッシュ (rm::Screen::Flash) と空の雷の光の強さ (%)。100: 作ったまま、0: 光らない")
    float flash = 100;
    RM_PROPERTY(Edit, Label="色覚の補正", Tooltip="見分けにくい色の差を、見分けやすい色へ移します (画面全体: 3D・2D・UI)")
    ColorVision colorVision = ColorVision::None;
    RM_PROPERTY(Edit, Label="補正の強さ", Min=0, Max=100, Step=5, Tooltip="色覚の補正の強さ (%)")
    float colorStrength = 100;
    RM_PROPERTY(Edit, Label="切り替えにするアクション", Tooltip="押すたびにオン / オフにするアクションの名前 (コンマで区切る。例: Run, Crouch)。ゲームの設定の入力で「切り替えにできる」を付けたアクションだけ効きます")
    std::string toggleActions;
    RM_PROPERTY(Edit, Label="音量 (全体)", Min=0, Max=100, Step=1, Tooltip="ゲームの音すべての大きさ (%)。ゲームの設定の音量に掛けます")
    float volumeMaster = 100;
    RM_PROPERTY(Edit, Label="音量 (BGM)", Min=0, Max=100, Step=1, Tooltip="BGM の大きさ (%)")
    float volumeMusic = 100;
    RM_PROPERTY(Edit, Label="音量 (効果音)", Min=0, Max=100, Step=1, Tooltip="BGM でない音の大きさ (%)")
    float volumeEffects = 100;
    RM_PROPERTY(Edit, Label="文字の大きさ", Min=0.8, Max=2, Step=0.1, Tooltip="ゲーム UI の文字の倍率 (0.8〜2.0)。絵やボタンの大きさは変えません。入りきらない文字は折り返し、「文字に合わせて伸ばす」の枠は伸びます")
    float textScale = 1;
    RM_PROPERTY(Edit, Label="字幕", Tooltip="会話の行・スクリプトの rm::Subtitle::Show の文を、画面の字幕の帯に出します")
    bool subtitles = true;
    RM_PROPERTY(Edit, Label="字幕の大きさ", Min=50, Max=200, Step=5, Tooltip="字幕の文字の大きさ (%)", ShowIf="subtitles")
    float subtitleSize = 100;
    RM_PROPERTY(Edit, Label="字幕の背景の濃さ", Min=0, Max=100, Step=5, Tooltip="字幕の下に敷く黒の濃さ (%)。0: 敷かない", ShowIf="subtitles")
    float subtitleBackground = 60;
    RM_PROPERTY(Edit, Label="話す人の名前を出す", Tooltip="字幕の前に「名前: 」を付けます", ShowIf="subtitles")
    bool subtitleSpeaker = true;
    RM_PROPERTY(Edit, Label="音の字幕も出す", Tooltip="字幕のある音 (音の取り込みの設定の「字幕の文」) が鳴ると「[足音]」のように出します", ShowIf="subtitles")
    bool soundCaptions = false;
    RM_PROPERTY(Edit, Label="音の向きを出す", Tooltip="場所のある音の字幕に、聞く人から見た向き (← → ↑ ↓。2D は ← → だけ) を付けます", ShowIf="subtitles")
    bool soundDirection = true;
};

// 遊ぶ人に見せる (変えてよい) 項目。見せない項目は、遊ぶ人のファイルに値があってもゲームの既定の値を使う。
RM_STRUCT(Label="遊ぶ人に見せる項目")
struct AccessibilityShown {
    RM_PROPERTY(Edit, Label="画面の揺れ") bool shake = true;
    RM_PROPERTY(Edit, Label="動きを減らす") bool reduceMotion = true;
    RM_PROPERTY(Edit, Label="点滅・フラッシュ") bool flash = true;
    RM_PROPERTY(Edit, Label="色覚の補正", Tooltip="色覚の補正と強さ") bool colorVision = true;
    RM_PROPERTY(Edit, Label="押しっぱなし ↔ 切り替え") bool toggle = true;
    RM_PROPERTY(Edit, Label="音量") bool volume = true;
    RM_PROPERTY(Edit, Label="文字の大きさ") bool textScale = true;
    RM_PROPERTY(Edit, Label="字幕", Tooltip="字幕のオン / オフ・大きさ・背景・名前・音の字幕・音の向き") bool subtitles = true;
};

// 字幕の帯 (作る人が決める。遊ぶ人は変えない)。
RM_STRUCT(Label="字幕の帯")
struct SubtitleBar {
    RM_PROPERTY(Edit, Label="画面の上に出す", Tooltip="オフ: 画面の下") bool top = false;
    RM_PROPERTY(Edit, Label="最大の行の数", Min=1, Max=8, Tooltip="一度に出す字幕の行の数。多いときは古い物から消えます") int maxLines = 3;
    RM_PROPERTY(Edit, Label="消える秒", Min=0.5, Max=30, Step=0.5, Tooltip="秒を決めなかった字幕 (会話の行・音の字幕) を出しておく秒") float seconds = 4;
};

RM_STRUCT(Label="アクセシビリティ")
struct AccessibilitySettings {
    RM_PROPERTY(Edit, Label="既定の値", Tooltip="遊ぶ人がまだ変えていないときの値")
    AccessibilityOptions defaults;
    RM_PROPERTY(Edit, Label="遊ぶ人に見せる項目", Tooltip="遊ぶ人が設定の画面 (とスクリプトの rm::Options) で変えてよい項目")
    AccessibilityShown shown;
    RM_PROPERTY(Edit, Label="字幕の帯", Tooltip="字幕を出す場所・行の数・秒") SubtitleBar subtitleBar;
};

}  // namespace rm::game_production
