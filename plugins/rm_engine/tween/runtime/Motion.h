#pragma once
// 部品「動き (Tween)」(docs/TWEEN.md 4): スクリプトを書かずに、浮き沈み・回り続ける・往復・ぽんと出る などを欄で。
// 1 つの物に何個でも付けてよい (浮き沈み + 回る)。動かし方はスクリプトの rm::Tween と同じ (TweenWorld・TweenMath)。
// 純粋なデータ: インスペクター・保存・Undo はリフレクションから。

#include "core/reflect/Reflect.h"
#include "rm_engine/tween/runtime/TweenMath.h"

namespace rm::tween {

RM_ENUM(Label="何を")
enum class MotionWhat {
    RM_ITEM(Label="位置") Position,
    RM_ITEM(Label="回転") Rotation,
    RM_ITEM(Label="大きさ") Scale,
    RM_ITEM(Label="色") Color,
};

RM_ENUM(Label="どう")
enum class MotionHow {
    RM_ITEM(Label="ここへ (To)") To,
    RM_ITEM(Label="今から足す (By)") By,
};

RM_STRUCT(Label="動き (Tween)")
struct Motion {
    RM_PROPERTY(Edit, Label="何を", Tooltip="位置・回転・大きさ・色 (透明度も) のどれを動かすか。2D の物は位置と大きさの X と Y、回転の Z を使います。色はメッシュかスプライトの色です")
    MotionWhat what = MotionWhat::Position;
    RM_PROPERTY(Edit, Label="どう", Tooltip="ここへ (To): 値の所へ / 今から足す (By): 動き始めたときの値に、値を足した所へ")
    MotionHow how = MotionHow::By;
    RM_PROPERTY(Edit, Label="値", Tooltip="位置 (m)・回転 (度)・大きさ (倍)。回転は 360 より大きくても回ります", ShowIf="what=Position|Rotation|Scale")
    Vec3 value{0, 0.5f, 0};
    RM_PROPERTY(Edit, Label="色", Tooltip="ここへ: その色へ / 今から足す: 今の色に足します (透明度も)", Min=0, Max=1, ShowIf="what=Color")
    Color color{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="秒", Tooltip="1 回 (往復は片道) にかかる秒", Min=0, Max=3600) float seconds = 1.f;
    RM_PROPERTY(Edit, Label="速さの曲線") TweenEase ease = TweenEase::InOut;
    RM_PROPERTY(Edit, Label="待つ (秒)", Tooltip="始めてから動き出すまで", Min=0, Max=3600) float delay = 0.f;
    RM_PROPERTY(Edit, Label="繰り返し", Tooltip="1 回 / 繰り返す (終わると始めに戻ってもう一度) / 往復 (行って戻る)")
    TweenLoop loop = TweenLoop::PingPong;
    RM_PROPERTY(Edit, Label="回数", Tooltip="繰り返す・往復の回数 (往復は行って戻って 1 回)。0: ずっと", Min=0, Max=1000000, ShowIf="loop=Repeat|PingPong")
    int count = 0;
    RM_PROPERTY(Edit, Label="Play で始める", Tooltip="切ると、スクリプトの rm::Tween::Play(物) で始めます")
    bool playOnStart = true;
};

}  // namespace rm::tween
