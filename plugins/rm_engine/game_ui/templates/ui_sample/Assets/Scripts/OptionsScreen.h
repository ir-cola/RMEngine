// 見本のスクリプト: 遊ぶ人の設定の画面 (表示のしかた・ウィンドウの大きさ・描く細かさ・垂直同期・FPS の上限・音量)。変えるとすぐ効き、「戻る」で
// 次に起動しても残る (rm::Options::Save)。表示のしかたか大きさを変えると「このままにしますか？」を出し、答えが無ければ
// 前の形に戻す (映らない形を選んでも、待てば戻る)。このスクリプトはキャンバスに付けます。行は「設定の行」、◀ ▶ と下のボタンは
// 「設定の操作のボタン」。画面は書き出したゲームで変わる (エディターの Play には窓が無いので、値だけが変わる)。
// A sample script: the player options screen (window mode, window size, 3D render scale, vsync, FPS limit, volume). Changes work at once and
// "Back" keeps them for the next start (rm::Options::Save). Changing the mode or the size asks "Keep this?" and goes back by
// itself when nobody answers. Put it on the canvas. The window changes in the exported game (the editor's Play has no window).
#pragma once

#include "RM.h"
#include "RMOptions.h"

#include <string>

RM_ENUM(Label="設定の画面の項目")
enum class OptionsItem {
    RM_ITEM(Label="表示のしかた") Mode,
    RM_ITEM(Label="ウィンドウの大きさ") Size,
    RM_ITEM(Label="垂直同期") VSync,
    RM_ITEM(Label="FPS の上限") TargetFps,
    RM_ITEM(Label="音量 (全体)") VolumeMaster,
    RM_ITEM(Label="音量 (BGM)") VolumeMusic,
    RM_ITEM(Label="音量 (効果音)") VolumeEffects,
    RM_ITEM(Label="描く細かさ (3D)") RenderScale,
};

RM_SCRIPT(Label="設定の画面")
struct OptionsScreen {
    RM_PROPERTY(Edit, Label="案内の文字", Tooltip="案内を出す「文字 (UI)」のエンティティ") rm::EntityRef hint;
    RM_PROPERTY(Edit, Label="確認の窓", Tooltip="「このままにしますか？」の窓。始めは無効にしておきます") rm::EntityRef confirm;
    RM_PROPERTY(Edit, Label="確認の文字", Tooltip="残りの秒を出す「文字 (UI)」のエンティティ") rm::EntityRef confirmText;
    RM_PROPERTY(Edit, Label="確認の始めのボタン", Tooltip="確認の窓を出したときに選ぶボタン") rm::EntityRef confirmButton;
    RM_PROPERTY(Edit, Label="元に戻す秒", Tooltip="この秒だけ答えが無ければ、前の表示に戻します", Min=1, Max=60) float revertSeconds = 10;
    RM_PROPERTY(Edit, Label="戻るシーン", Tooltip="「戻る」で切り替えるシーンの名前 (.rmscene は付けない)") std::string back = "Title";
    RM_PROPERTY(Edit, Label="自動で試す", Tooltip="始めに表示のしかたを変えて戻し、コンソールに結果を出します (書き出しの確かめ用。保存はしない)") bool selfTest = false;
    RM_TRANSIENT() float left = 0;  // 元に戻すまでの秒 (0: 聞いていない)
    RM_TRANSIENT() int beforeMode = 0;  // 変える前の形
    RM_TRANSIENT() int beforeWidth = 0;
    RM_TRANSIENT() int beforeHeight = 0;
    RM_TRANSIENT() RmEntityId chosen = 0;  // 聞く前に押したボタン
    RM_TRANSIENT() int testStep = 0;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    void EndPlay(rm::Entity self);

    // ◀ ▶: 項目を 1 つ前 / 次に (step: -1 / 1)。
    void Change(OptionsItem item, int step, rm::Entity button);
    // 下のボタンと、確認の窓のボタン。
    void Defaults(rm::Entity button);
    void Back();
    void Keep();
    void Revert();

    // (中で使う)
    void Ask(rm::WindowMode mode, rm::ScreenSize size, rm::Entity button);
    void CloseAsk();
    void SelfTest();
};
