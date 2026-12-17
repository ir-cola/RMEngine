// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: RPG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// RPG の町の人: 主人公が近くで決定を押すと話す。役目で、宿屋 (お金で泊まって回復)・道具屋 (薬を買う)・セーブ (女神の像) に
// なる。話すのは「RPG のゲーム」(タグ RpgNpc)。
#pragma once

#include "RM.h"

#include <string>
#include <vector>

namespace rm::rpg {

RM_ENUM(Label="町の人の役目")
enum class RpgRole {
    RM_ITEM(Label="話すだけ") Talk,
    RM_ITEM(Label="宿屋") Inn,  // お金で泊まると体力が全部回復する
    RM_ITEM(Label="道具屋") Shop,  // 薬を売る
    RM_ITEM(Label="セーブ") Save,  // ここでセーブできる
};

RM_SCRIPT(Label="RPG の町の人")
struct RpgNpc {
    RM_PROPERTY(Edit, Label="役目") RpgRole role = RpgRole::Talk;
    RM_PROPERTY(Edit, Label="セリフ", Tooltip="1 つが 1 ページ。宿屋・道具屋・セーブでは最初に言う") std::vector<std::string> lines;
    RM_PROPERTY(Edit, Label="値段 (G)", Tooltip="宿屋: 1 泊 / 道具屋: 薬 1 つ", Min=0, Max=1000000) int price = 10;
    RM_PROPERTY(Edit, Label="話せる距離 (m)", Min=0, Max=100) float radius = 1.3f;

    void BeginPlay(rm::Entity self) { self.SetTag("RpgNpc"); }
};

}  // namespace rm::rpg
