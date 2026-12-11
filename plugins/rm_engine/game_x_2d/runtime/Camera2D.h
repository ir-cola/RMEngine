#pragma once
// ゲーム制作 × 2D - 2D のゲームのカメラ部品: ゲームが何を見るか、Transform 2D が決める場所
// (エンティティの場所が真ん中) から。ゲームはゲーム設定の 最初のカメラ で選んだカメラ越しに、
// ゲーム画面の形で見る。背景はカメラ自身の色がなければゲーム設定の 背景の色。
// 純粋 (I/O も描画もしない)。tests/TestSpace2d.cpp でテストする。
//
// エンティティと一緒に回る (親も含めたワールドの回転)。エンティティの拡大縮小は
// 見える範囲を変えない (変えるのは 見える大きさ)。
//
// 3D のゲームでは、3D の上に重ねる を付けたカメラが、ゲームビューで 3D の絵の上に 2D の絵を
// 重ねる (背景なし)。使うのは 最初のカメラ が カメラ (2D) ならそれ、そうでなければ階層で
// 最初の有効なもの。

#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/CameraShake.h"
#include "rm_engine/game_production/runtime/ScreenViews.h"
#include "rm_engine/space2d/runtime/View2D.h"

namespace rm::game_production {
struct SystemContext;
}

namespace rm::game_x_2d {

RM_STRUCT(Label="カメラ (2D)")
struct Camera2D {
    RM_PROPERTY(Edit, Label="見える大きさ", Tooltip="画面の縦に映る長さの半分 (単位)。小さいほど大きく映ります", Min=0.001, Max=100000)
    float size = 5.f;
    RM_PROPERTY(Edit, Label="自分の背景の色を使う", Tooltip="外すと、ゲームの設定の「背景の色」で塗ります") bool ownBackground = false;
    RM_PROPERTY(Edit, Label="背景の色", Tooltip="「自分の背景の色を使う」のとき", Min=0, Max=1) Color background{0.10f, 0.10f, 0.12f, 1};
    RM_PROPERTY(Edit, Label="3D の上に重ねる", Tooltip="ゲームの空間が 3D のとき、このカメラで見た 2D の絵をゲームビューの 3D の上に重ねます (点数や体力の表示など)。背景は塗りません")
    bool overlay = true;
    RM_PROPERTY(Edit, Label="映し方", Tooltip="ゲームのカメラでないときも画面の隅に重ねる (ミニマップ)・映す絵に描く。画面分けはシーンの設定の「画面分け」")
    game_production::CameraOutput output;
    // Play の間だけの揺れ (スクリプトの rm::Camera2D::Shake。保存もインスペクターへの表示もしない)。ViewOf が映すときだけ足す。
    RM_TRANSIENT() game_production::CameraShake shake;
};

// `world` (場所と回転) に置いたカメラ越しに、`viewHeight` DIP の絵をどう見るか。揺れ (camera.shake) も含める
// (ゲームビュー・書き出したゲームが同じに使う: 揺らす道は 1 本)。
space2d::Camera2D ViewOf(const Camera2D& camera, const space2d::Mat3& world, float viewHeight);
// `world` に置いたカメラの回転 (度)。反転した親の下 (大きさ X が -1 など) では Y 軸 (上) から取る
// (X 軸から取ると 180 度回り、ゲームの絵が上下逆さまになる)。
float CameraRotation(const space2d::Mat3& world);
// `aspect` (幅 / 高さ) の絵に対してカメラが (平面で) 見る範囲: その半分の大きさ。
Vec2 HalfExtent(const Camera2D& camera, float aspect);
// 何かを描く前に絵を塗りつぶす色。
Color BackgroundOf(const Camera2D& camera, Color gameBackground);
// システム (Frame): カメラ (2D) の揺れを進める。
void RunCamera2DShake(game_production::SystemContext& ctx);

}  // namespace rm::game_x_2d
