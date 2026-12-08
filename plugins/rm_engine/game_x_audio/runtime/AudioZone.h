#pragma once
// ゲーム制作 × 音 - 音の環境 (docs/AUDIO_MIXER.md 8 章。段階 ②): 箱か球の範囲。聞く人 (ゲームのカメラ) が中にいる間、
// ミキサーのスナップショットを掛ける (洞窟に入るとリバーブ、水の中でこもる)。境は「境のぼかし」の幅で少しずつ。
// 重なったら全部掛ける (優先の低い物から順に重ねる: 高い物が上)。3D でも 2D でも同じ (2D: 球は円、箱は z を見ない)。
//
// 重み = 強さ × (範囲の中へ入った深さ ÷ 境のぼかし)。深さ = 一番近い面 (球: 表面) までの距離。外: 0。
// 大きさにはエンティティの大きさ (Transform) を掛ける (AudioService が世界の大きさにして ZoneWeight に渡す)。

#include "base/Math.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/Scene.h"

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

// --- 世界の中で (AudioService が毎フレーム。エディターのシーンビューの範囲も同じ物を使う) ---
// エンティティの置き場所: 世界の中心、向きの 3 軸 (長さ 1)、軸ごとの大きさ。親の Transform も掛けた世界の行列
// (space3d::WorldMatrix / space2d::WorldMatrix) から。ゆがみ (親の不均一な大きさ × 回転) は見ない (近い値)。
struct ZonePlace {
    Vec3 center{0, 0, 0};
    Vec3 axisX{1, 0, 0}, axisY{0, 1, 0}, axisZ{0, 0, 1};
    Vec3 scale{1, 1, 1};
    bool flat = false;  // Transform 2D の物 (2D のゲーム): z を見ない
};
// `entity` の置き場所 (Transform をたどる。無ければ Transform 2D)。どちらも無い・無いエンティティ: false。
bool ZonePlaceOf(const game_production::Scene& scene, int entity, ZonePlace& out);
// エンティティが 2D の物か (Transform 2D を持ち、Transform を持たない)。
bool IsFlatEntity(const game_production::Scene& scene, int entity);
// 聞く人 `listener` (世界) での `zone` の重み (強さを掛けた 0..1)。箱の大きさ・半径にはその置き場所の大きさを掛ける
// (半径は一番大きい向き)。境のぼかしは世界の長さのまま (大きさを掛けない)。
float ZoneWeightAt(const AudioZone& zone, const ZonePlace& place, Vec3 listener);

}  // namespace rm::game_x_audio
