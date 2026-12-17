#pragma once
// ゲーム制作 × 3D - 3D モデル (形はファイルから) として描くエンティティ。Transform で置く。
// モデルが無い (または読めない) ときは、これまでどおり箱で描く。または、ファイルなしで作る
// 単純な形 (形: 箱 / 球 / 円柱 / カプセル / 平面 / 円錐 / 四角錐 - 3D 空間の Primitives.h、大きさはそこ):
// 階層の 追加 ▸ 3D オブジェクト が、これらのエンティティを作る。
//
// `model` はアセットの参照 (ファイルの .meta にある id): アセット パネルや Explorer で
// ファイルを動かしたり名前を変えたりしても失われない。参照より前のデータはプロジェクト内の
// パス ("Assets/Models/robot.glb") を持っていた。それはそのまま読み、別のモデルを選ぶまで
// 見つかる (SoftwareHost::AssetFile)。

#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/Primitives.h"

#include <optional>
#include <string>
#include <vector>

namespace rm::game_x_3d {

RM_ENUM(Label="形")
enum class MeshShape {
    RM_ITEM(Label="モデル") Model,
    RM_ITEM(Label="箱") Box,
    RM_ITEM(Label="球") Sphere,
    RM_ITEM(Label="円柱") Cylinder,
    RM_ITEM(Label="カプセル") Capsule,
    RM_ITEM(Label="平面") Plane,
    RM_ITEM(Label="円錐") Cone,
    RM_ITEM(Label="四角錐") Pyramid,
    RM_ITEM(Label="アーチ") Arch,  // 2026-12-11
};

// 描く単純な形。nullopt: モデル (MeshShape::Model)。
inline std::optional<space3d::Shape> ShapeOf(MeshShape s) {
    switch (s) {
        case MeshShape::Model: return std::nullopt;
        case MeshShape::Box: return space3d::Shape::Box;
        case MeshShape::Sphere: return space3d::Shape::Sphere;
        case MeshShape::Cylinder: return space3d::Shape::Cylinder;
        case MeshShape::Capsule: return space3d::Shape::Capsule;
        case MeshShape::Plane: return space3d::Shape::Plane;
        case MeshShape::Cone: return space3d::Shape::Cone;
        case MeshShape::Pyramid: return space3d::Shape::Pyramid;
        case MeshShape::Arch: return space3d::Shape::Arch;
    }
    return std::nullopt;
}

// マテリアルの無い単純な形と、読めないモデルの代わりの箱の色 (書き出したゲームと、エディターのゲームビュー。
// テーマで変わらない: ゲームの見た目はエディターの黒と白に左右されない)。
inline constexpr Color kPlainShapeColor{0.78f, 0.80f, 0.84f, 1};

RM_STRUCT(Label="メッシュ (3D モデル)")
struct MeshRenderer {
    RM_PROPERTY(Edit, Label="形", Tooltip="モデル: 下で選んだ 3D モデルのファイルで描きます / 箱・球・円柱・カプセル・平面・円錐・四角錐・アーチ: ファイルなしで、その形で描きます (大きさは 1。カプセルは高さ 2、平面は 10 x 10)")
    MeshShape shape = MeshShape::Model;
    // 2026-12-11 (docs/NEXT_DESIGN.md 3-b)。コライダーの「メッシュ」も同じ値で当たる。
    RM_PROPERTY(Edit, Label="アーチの太さ", Tooltip="脚と弧の太さ (外の幅に対する割合)", Min=0.05, Max=0.5, Step=0.01, ShowIf="shape=Arch") float archThickness = 0.2f;
    RM_PROPERTY(Edit, Label="アーチを分ける数", Tooltip="弧をいくつの四角に分けるか (多いほど丸い。当たりのかけらの数も同じ)", Min=4, Max=32, ShowIf="shape=Arch") int archSegments = 12;
    RM_PROPERTY(Edit, Label="モデル", Tooltip="3D モデルのアセット (.gltf / .glb / .vrm / .obj / .fbx が読めます)。アセットのパネルからドラッグするか、クリックして選びます", AssetKind="model") AssetRef model;  // (形 is モデル)
    // マテリアル (Material.h の .rmmat): 形は 0 番で塗る。モデルは i 番がモデル自身の i 番の材質の
    // 代わり (空の欄はモデルのまま)。無い (前のデータ): 形は灰色、モデルはファイルの材質のまま。
    RM_PROPERTY(Edit, Label="マテリアル", Tooltip="見た目 (.rmmat。アセットのパネルの右クリック →「作成」→「マテリアル」で作ります)。形は 1 つ目で塗ります。モデルは i 番目がモデルの i 番目の材質の代わりで、空の欄はモデルのままです", AssetKind=".rmmat")
    std::vector<AssetRef> materials;
    // 2026-12-07 (物の Tween の色・透明度: docs/TWEEN.md 7)。
    RM_PROPERTY(Edit, Label="色", Tooltip="モデルとマテリアルの色に掛けます (白でそのまま)。透明度を 1 より下げると、不透明の材質も透けて描きます。0 では描きません (影も落としません)", Min=0, Max=1)
    Color color{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="影を落とす") bool castShadows = true;
    // 自動の LOD (docs/LOD.md 2-d。2026-12-17)。前のデータは欄が無いので使う (オン)。
    RM_PROPERTY(Edit, Label="LOD を使う", Tooltip="遠くでは三角形を減らした段で描きます (段はモデルの取り込みの設定「LOD を作る」で作ります)。外すと下の段にいつも固定します", ShowIf="shape=Model")
    bool useLod = true;
    RM_PROPERTY(Edit, Label="段を固定", Tooltip="LOD を使わないときに描く段 (0: もとの形。近くでしか見ない主人公など)。モデルに無い段は一番粗い段", Min=0, Max=3, ShowIf="shape=Model&!useLod")
    int fixedLod = 0;
    // Play の中でその場で作った形 (MadeMeshes.h の番号。斬ったかけら: docs/SLICE.md 4 章)。0 以外: 形とモデルの代わりに
    // それを描き、物理のコライダー「メッシュ」もそれで当たる。保存しない (Play のコピーと一緒に捨てる)。
    RM_TRANSIENT() int made = 0;
};

// 描く色: その物の色 (マテリアルが無い形は kPlainShapeColor、ほかは白) に メッシュ の 色 を掛けたもの。ゲームビュー・
// 書き出したゲーム・シーンビューが同じに使う (アルファ 0 は描かない: MeshShown)。
constexpr Color Tinted(Color base, Color tint) { return {base.r * tint.r, base.g * tint.g, base.b * tint.b, base.a * tint.a}; }
inline bool MeshShown(const MeshRenderer& m) { return m.color.a > 0; }
// 描くときの LOD の段 (space3d::MeshDraw::lod): -1 = 画面の大きさで選ぶ・0.. = その段に固定。ゲームビュー・書き出したゲーム・シーンビューが同じに使う。
inline int LodOf(const MeshRenderer& m) { return m.useLod ? -1 : (m.fixedLod < 0 ? 0 : m.fixedLod > 3 ? 3 : m.fixedLod); }
// 速度の絵が物の動きを覚える番号 (space3d::MeshDraw::motionId / Box::motionId): エンティティの番号から (0 にならない)。
inline uint64_t MotionIdOf(int entity) { return static_cast<uint64_t>(static_cast<uint32_t>(entity)) + 1; }
// アーチの欄 (形がアーチでないときも値は返す: 使われない)。
inline space3d::ArchParams ArchOf(const MeshRenderer& m) { return space3d::Clamped({m.archThickness, m.archSegments}); }

}  // namespace rm::game_x_3d
