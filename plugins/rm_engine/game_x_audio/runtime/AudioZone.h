#pragma once
// ゲーム制作 × 音 - 音の環境 (docs/AUDIO_MIXER.md 8 章。段階 ②): 箱か球の範囲。聞く人 (ゲームのカメラ) が中にいる間、
// ミキサーのスナップショットを掛ける (洞窟に入るとリバーブ、水の中でこもる)。境は「境のぼかし」の幅で少しずつ。
// 重なったら全部掛ける (優先の低い物から順に重ねる: 高い物が上)。3D でも 2D でも同じ (2D: 球は円、箱は z を見ない)。
//
// 重み = 強さ × (範囲の中へ入った深さ ÷ 境のぼかし)。深さ = 一番近い面 (球: 表面) までの距離。外: 0。
// 大きさにはエンティティの大きさ (Transform) を掛ける (AudioService が世界の大きさにして ZoneWeight に渡す)。

#include "base/Math.h"
#include "core/reflect/Reflect.h"

#include <string>

namespace rm::game_x_audio {

RM_ENUM(Label="範囲の形")
enum class ZoneShape {
    RM_ITEM(Label="箱") Box,
    RM_ITEM(Label="球 (2D: 円)") Sphere,
};

RM_STRUCT(Label="音の環境")
struct AudioZone {
    // ミキサーのスナップショットの id (インスペクターはミキサーのスナップショットの名前から選ぶ)。空: 何もしない。
    RM_PROPERTY() std::string snapshot;
    RM_PROPERTY(Edit, Label="形") ZoneShape shape = ZoneShape::Box;
    RM_PROPERTY(Edit, Label="箱の大きさ", Tooltip="幅・高さ・奥行き (Transform の大きさを掛けます)", Min=0, Max=100000, ShowIf="shape=Box") Vec3 size{10, 5, 10};
    RM_PROPERTY(Edit, Label="半径", Tooltip="Transform の大きさ (一番大きい向き) を掛けます", Min=0, Max=100000, ShowIf="shape=Sphere") float radius = 5;
    RM_PROPERTY(Edit, Label="境のぼかし", Tooltip="範囲の端からこの距離だけ内側へ入ると、全部掛かります (その間は少しずつ)。0: 入ったとたんに全部", Min=0, Max=1000, Step=0.1) float blend = 2;
    RM_PROPERTY(Edit, Label="強さ", Min=0, Max=1, Step=0.01, Tooltip="1: スナップショットのとおり。0.5: 半分だけ混ぜる") float strength = 1;
    RM_PROPERTY(Edit, Label="優先", Min=-100, Max=100, Tooltip="重なった環境は、大きい物ほど上に掛かります (洞窟の中の小部屋を大きく)") int priority = 0;
};

// 範囲の中心から見た聞く人の場所 `local` (範囲の向きで。大きさは掛けない) での重み (強さを掛ける前の 0..1)。
// `size` (箱の幅・高さ・奥行き) と `radius` は世界の大きさ (Transform の大きさを掛けた物)。`flat` (2D): 箱は z、球は z を見ない。
float ZoneWeight(ZoneShape shape, Vec3 local, Vec3 size, float radius, float blend, bool flat = false);

}  // namespace rm::game_x_audio
