#pragma once
// アニメーション × 物理 - ラグドールの体の形 (docs/RAGDOLL.md 4 章)。純粋 (物理もシーンも描画もない)。
// tests/TestRagdoll.cpp でテストする。
//
//   AutoParts   骨の名前と長さとモデルの太さから、部品「ラグドール」の体の一覧を作る (インスペクターの「骨から作る」と、
//               一覧が空のときの Play)
//   BuildShape  体の一覧から、Play で作る体の形 (骨の番号・親の体・休みの姿勢・カプセル・関節の軸と角度) を決める
//               (Play の体・シーンビューの印が同じものを使う)

#include "base/Math.h"
#include "rm_engine/animation_x_physics/runtime/Ragdoll.h"
#include "rm_engine/space3d/runtime/Skeleton.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::animation_x_physics {

// 人の骨の役 (名前から)。
enum class BoneRole { None, Pelvis, Spine, Neck, Head, UpperArm, LowerArm, Hand, UpperLeg, LowerLeg, Foot };

// 骨の名前の役と左右 (`side`: -1 左・+1 右・0 どちらでもない)。手足は左右が無いと None。
// 例: "mixamorig:LeftForeArm" → LowerArm (左)、"J_Bip_R_UpperLeg" → UpperLeg (右)、"calf_l" → LowerLeg (左)、"Hips" → Pelvis。
BoneRole RoleOf(std::string_view bone, int* side = nullptr);

// スクリプトが言う骨の名前 `asked` が、モデルの骨 `name` か。同じ名前か、前置き (「mixamorig:」「Armature|」「Root/」) を
// 除いた名前が同じ: "Head" は "mixamorig:Head" に当たる (大文字小文字は区別する)。
bool SameBone(std::string_view name, std::string_view asked);

// 骨の休みの姿勢の骨の行列 (モデルの空間): バインドの形 (inverseBind の逆) が使えればそれ、無ければ骨の rest を親から掛けたもの。
std::vector<space3d::Mat4> RestModel(const space3d::SkinData& skin);

// 骨から作る。`scale`: モデルの空間の長さ 1 が何 m か (物の大きさ)。`totalMass`: 全部の体の重さの和 (kg)。
// 人型 (腰と頭と手足 2 本以上の名前がある): 腰・背骨 2 つまで・頭・上腕・前腕・手・腿・すね・足。
// それ以外: 根の骨と、子までの長さが背の高さの 8% 以上の骨 (長い順に 24 本まで)。骨の番号の順 (親が先)。
std::vector<RagdollPart> AutoParts(const space3d::SkinData& skin, float scale, float totalMass);

// Play で作る 1 つの体 (骨の番号の順。親が先)。長さと位置は m (scale を掛けたもの)。向きは「休みの空間」
// (モデルの空間を scale 倍した空間。物の向きは掛けない)。
struct PartShape {
    int bone = -1;             // 骨の番号
    int parent = -1;           // 親の体 (この並びの番号。-1: 根)
    std::string name;          // 骨の名前
    Vec3 restPosition{0, 0, 0};    // 休みの姿勢の骨の位置
    space3d::Quat restRotation{};  // 休みの姿勢の骨の向き (大きさを除いたもの)
    Vec3 dir{0, 1, 0};         // 骨の空間で、カプセルの向き (長さ 1。骨の位置から)
    float length = 0;          // カプセルの端から端 (m。骨の位置から dir へ)
    float radius = 0.05f;
    float mass = 1;
    Vec3 bend{1, 0, 0};        // 骨の空間で、前後に曲がる軸 (dir と直角・長さ 1)
    float swing = 0, swingSide = 0, twist = 0, bendCenter = 0;  // ラジアン
    bool kinematic = false;    // 一部だけのときの上の端 (アニメーションについて行く。崩れない)
    bool driven = true;        // 骨の姿勢を体から置く (上の端は置かない)
};

struct RagdollShapeResult {
    std::vector<PartShape> parts;
    bool partial = false;               // 「この骨から下だけ」で、上の端がある
    std::vector<std::string> problems;  // 無い骨・同じ骨の 2 つ目・下に体が無い骨 (ログに 1 回)
};

// 体の一覧 `parts` (空なら AutoParts) から体の形を作る。`fromBone`: 空なら全身。骨の名前なら、その骨と下の骨の体だけを
// 崩れる体にし、その上で一番近い体 (無ければ全身) を動かない上の端 (kinematic) にする。それ以外の体は作らない。
RagdollShapeResult BuildShape(const space3d::SkinData& skin, std::span<const RagdollPart> parts, float scale, std::string_view fromBone,
                              float totalMass);

}  // namespace rm::animation_x_physics
