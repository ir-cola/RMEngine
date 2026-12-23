#pragma once
// ゲーム制作 × エフェクト - 部品「エフェクト」(docs/EFFECTS.md 2-3): 物の所でエフェクト (.rmeffect) を出す。
// 純粋なデータ: インスペクター・保存・Undo はリフレクションから。時刻を進めるのはシステム「エフェクト」(EffectWorld)、
// 描くのは 3D の絵の描き手 (EffectDraw)。止まっているエディターでは、選んだ物のエフェクトがシーンビューでくり返し出る。

#include "base/Ref.h"
#include "core/reflect/Reflect.h"

namespace rm::game_x_effects {

RM_STRUCT(Label="エフェクト")
struct EffectSource {
    RM_PROPERTY(Edit, Label="エフェクト", Tooltip="出すエフェクト (.rmeffect)。タブ「エフェクト」で作ります", AssetKind=".rmeffect") AssetRef effect;
    RM_PROPERTY(Edit, Label="始めから出す", Tooltip="外すと、スクリプトの rm::Effects::Play(物) で出します (止まっているときのシーンビューでは、選ぶと出ます)")
    bool playOnStart = true;
    RM_PROPERTY(Edit, Label="速さ", Tooltip="時間の進み方の倍率 (2 で倍の速さ)", Min=0, Max=10, Step=0.05) float speed = 1;
    // スクリプトの rm::Effects::Spawn が作った物 (終わったら物ごと消す)。保存しない。
    RM_TRANSIENT() bool spawned = false;
};

}  // namespace rm::game_x_effects
