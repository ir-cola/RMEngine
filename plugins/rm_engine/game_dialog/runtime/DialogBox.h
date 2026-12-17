#pragma once
// 部品「会話の窓 (UI)」(docs/LANGUAGE_DIALOG.md 6 章)。キャンバスに付け、今の UI の部品を名指す (見た目は文字・画像・ボタンのまま)。
// 会話のサービス (DialogService) が、会話の間にそこへ名前・文・顔・選択肢を入れる。

#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <string>
#include <vector>

namespace rm::game_dialog {

RM_STRUCT(Label="会話の窓 (UI)")
struct DialogBox {
    RM_PROPERTY(Edit, Label="名前の文字", Tooltip="話す人の名前を入れる 文字 (UI)。名前の無い行では隠します (空: 名前を出さない)") EntityRef nameText;
    RM_PROPERTY(Edit, Label="文の文字", Tooltip="話す文を入れる 文字 (UI)。文字送りで 1 文字ずつ出ます") EntityRef bodyText;
    RM_PROPERTY(Edit, Label="顔の画像", Tooltip="顔を入れる 画像 (UI)。顔の無い行では隠します (空: 顔を出さない)") EntityRef faceImage;
    RM_PROPERTY(Edit, Label="次への印", Tooltip="文を出し終えて決定を待つ間だけ出す物 (▼ など。空: なし)") EntityRef nextMark;
    RM_PROPERTY(Edit, Label="選択肢のボタン", Tooltip="ボタン (UI) の並び。選択肢の数だけ出し、ボタンの子の 文字 (UI) に選択肢の文を入れます")
    std::vector<EntityRef> choices;
    RM_PROPERTY(Edit, Label="ログの文字", Tooltip="これまでの会話を全部入れる 文字 (UI)。スクロールの中に置きます (空: なし)") EntityRef logText;
    RM_PROPERTY(Edit, Label="文字送りの速さ", Tooltip="1 秒に出す文字の数。0 ですぐ全部", Min=0, Max=1000) float charsPerSecond = 30;
    RM_PROPERTY(Edit, Label="早送りのアクション", Tooltip="ゲームの設定の入力のアクションの名前。押している間は文字をすぐ出し、どんどん進みます (選択肢では止まります。空: なし)")
    std::string skipAction;
    RM_PROPERTY(Edit, Label="字幕でも出す", Tooltip="行の文を字幕の帯にも出します (プラグイン「アクセシビリティ」が入っていて、遊ぶ人が字幕をオンにしているとき。声だけの会話・ムービーに)")
    bool subtitles = false;
};

}  // namespace rm::game_dialog
