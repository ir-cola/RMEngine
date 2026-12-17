// 見本のスクリプト: アクション (既定は Fire: クリックか Z) で、自分のラグドールを入れて押す / 外して戻す。崩れて止まったら、
// 少し待って自分で起き上がる (アニメーションへフェードで戻る)。
// A sample script: the action (Fire by default: click or Z) turns this object's ragdoll on and pushes it, or turns it off.
// After it falls and stops, it gets up by itself after a while (fades back to the animation).
#pragma once

#include "RM.h"

#include <string>

RM_SCRIPT(Label="ラグドールを押す")
struct RagdollPusher {
    RM_PROPERTY(Edit, Label="アクション", Tooltip="押すと、崩れていなければ崩して押し、崩れていれば戻します (ゲームの設定の「入力」の名前)") std::string action = "Fire";
    RM_PROPERTY(Edit, Label="押す骨", Tooltip="押す体の骨 (前置きの「mixamorig:」は無くてよい)。空: 全部の体を重さで分けて押す") std::string bone = "Spine2";
    RM_PROPERTY(Edit, Label="押す強さ (N·s)", Tooltip="自分の後ろへ押す強さ (少し上向きも足します)", Min=0, Max=1000) float push = 30.f;
    RM_PROPERTY(Edit, Label="起き上がるまで (秒)", Tooltip="崩れて止まってから、この秒数で起き上がります (0: 起き上がらない)", Min=0, Max=60) float getUpAfter = 2.f;
    RM_TRANSIENT() float still = 0;

    void Tick(rm::Entity self, float dt);
};
