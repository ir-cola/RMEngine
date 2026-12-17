// 見本のスクリプト: 設定の画面の 1 つの行。スライダーかトグルに付け、遊ぶ人の設定 (rm::Options) の 1 つの欄と結ぶ。
// 始めと、ほかの所で設定が変わったとき (OnEvent の "OptionsChanged": 既定に戻す …) に値を部品に出し、遊ぶ人が部品を
// 動かしたら (rm::UI::kChanged) 設定に書く (すぐ効く。残すのは「保存」)。「名前の文字」に今の値も出す。
//   数の欄 (画面の揺れ …): スライダーの値をそのまま。最小・最大・刻みはスライダーで決める
//   オン / オフの欄 (字幕 …): トグル
//   選ぶ欄 (色覚の補正): スライダーの 0, 1, 2 … を「選ぶもの」の順に
//   名前の並びの欄 (切り替えにするアクション): トグルのオンで「並びの名前」を足し、オフで外す
// A sample script: one row of the settings screen. Put it on a slider or toggle to tie it to one field of the player
// settings (rm::Options). Shows the value at the start and when settings change elsewhere ("OptionsChanged"), and
// writes it when the player moves the control (works at once; "Save" keeps it). Also shows the value on the label.
#pragma once

#include "RM.h"

#include <string>

RM_ENUM(Label="設定の欄の種類")
enum class OptionKind {
    RM_ITEM(Label="数 (スライダー)") Number,
    RM_ITEM(Label="オン / オフ (トグル)") Toggle,
    RM_ITEM(Label="選ぶ (スライダーの番号)") Choice,
    RM_ITEM(Label="名前の並びに入れる (トグル)") ListItem,
};

RM_SCRIPT(Label="設定の行")
struct OptionControl {
    RM_PROPERTY(Edit, Label="組", Tooltip="遊ぶ人の設定の組 (プラグイン「アクセシビリティ」: accessibility)") std::string group = "accessibility";
    RM_PROPERTY(Edit, Label="欄", Tooltip="欄の名前 (shake・subtitles …。ヘルプか Accessibility.h)") std::string field = "shake";
    RM_PROPERTY(Edit, Label="種類") OptionKind kind = OptionKind::Number;
    RM_PROPERTY(Edit, Label="名前", Tooltip="「名前の文字」に出す名前") std::string title = "画面の揺れ";
    RM_PROPERTY(Edit, Label="名前の文字", Tooltip="名前と今の値を出す「文字 (UI)」のエンティティ") rm::EntityRef label;
    RM_PROPERTY(Edit, Label="単位", Tooltip="値の後ろに付ける文字 (% など)") std::string unit = "%";
    RM_PROPERTY(Edit, Label="選ぶもの", Tooltip="種類が「選ぶ」のとき: 欄に書く名前をコンマで (None,Protan …)") std::string choices;
    RM_PROPERTY(Edit, Label="選ぶものの名前", Tooltip="「選ぶもの」と同じ順に、見せる名前をコンマで") std::string choiceNames;
    RM_PROPERTY(Edit, Label="並びの名前", Tooltip="種類が「名前の並びに入れる」のとき: 入れる名前 (Run など)") std::string item = "Run";

    void BeginPlay(rm::Entity self);
    void OnEvent(rm::Entity self, const rm::Event& e);
    // 設定の値を部品と名前の文字に出す。
    void Show(rm::Entity self);
};
