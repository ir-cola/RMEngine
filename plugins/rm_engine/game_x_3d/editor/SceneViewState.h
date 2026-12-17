#pragma once
// ユーザーが、ゲームの 3D シーンビューをどう見るか: カメラ (3D と 2D)、選んだギズモとその刻み、影のオン / オフ。
// パネルのレイアウト (UserSettings/Layout.json) の隣に残し、プロジェクトには入れない - ここに
// 1 度だけ書くので、保存と読み込みは定義から作られる (憲法 9)。インスペクターには出さない。

#include "rm_engine/space3d/editor/Gizmo.h"
#include "rm_engine/space3d/runtime/View.h"

namespace rm::game_x_3d {

RM_STRUCT()
struct SceneViewState {
    RM_PROPERTY() space3d::OrbitView camera;
    // 2D (上の帯の 3D / 2D): 同じシーンを、正面 (+Z を向く) から平行投影で見る。そのときのカメラは
    // `flatCamera` (3D の `camera` はそのまま残り、3D に戻すと元の見え方)。
    RM_PROPERTY() bool flat = false;
    RM_PROPERTY() space3d::OrbitView flatCamera{.yaw = 0.f, .pitch = 0.f, .orthographic = true};
    RM_PROPERTY() space3d::gizmo::Tool tool = space3d::gizmo::Tool::Move;
    // 選択の道具 (Q): ギズモを出さず、クリックで選ぶだけ。外れているときは `tool` のギズモ。
    RM_PROPERTY() bool selecting = false;
    RM_PROPERTY() space3d::gizmo::Space space = space3d::gizmo::Space::Local;
    RM_PROPERTY() space3d::gizmo::Pivot pivot = space3d::gizmo::Pivot::Each;
    // グリッド配置 (ギズモの刻み): Ctrl を押している間。snapAlways (グリッド配置のボタン) のときは常に
    // 刻みで、Ctrl でなめらかに動く。
    RM_PROPERTY(Min=0.001, Max=1000) float snapMove = 0.25f;  // ワールドの単位
    RM_PROPERTY(Min=0.1, Max=180) float snapDegrees = 15.f;
    RM_PROPERTY(Min=0.001, Max=10) float snapScale = 0.1f;   // 始めたときのスケールに対して
    RM_PROPERTY() bool snapAlways = false;
    // ライトの影 (床と物の上): 影 ボタン。
    RM_PROPERTY() bool shadows = true;
    // シーンビューにも出すシーンの 空 (ゲームビューとプレビューは常に出す): 空。
    RM_PROPERTY() bool sky = true;
    // シーンビューにもかけるシーンの 仕上げ (トーンマップ・露出。ゲームビューは常に): 仕上げ。
    RM_PROPERTY() bool post = true;
    // Play 中: ゲームのスクリプトが描く線 (rm::Debug) - デバッグ ボタン。
    RM_PROPERTY() bool debugDraw = true;
    // プラグインがシーンの上に見せる線 (物理: コライダー) を、選んだものだけでなくすべての物に出す - 形。
    RM_PROPERTY() bool allShapes = false;
    // 自動の LOD の段を色で見る (段 1 = 緑・段 2 = 黄・段 3 = 赤。docs/LOD.md 2-e) - LOD。シーンビュー自身のカメラだけ。
    RM_PROPERTY() bool lodColors = false;
    // 右ドラッグで見回している間の W A S D・Space・Ctrl の速さに掛ける数 (上の帯の右端の「移動の速さ」。
    // 範囲は SceneView3D.cpp の kFlySpeedMin / Max: 使うときに収める)。
    RM_PROPERTY() float flySpeed = 1.f;
};

}  // namespace rm::game_x_3d
