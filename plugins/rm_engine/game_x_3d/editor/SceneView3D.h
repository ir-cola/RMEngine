#pragma once
// ゲームの 3D シーンビュー (コネクター ゲーム制作 × 3D): 床の格子と軸、Transform を持つ
// すべてのエンティティをその場所の箱で (親も含める)、選んだものは輪郭付き。
// カメラは Unity と同じように動く:
//
//   右ドラッグ          見回す (目は動かない);  + W A S D / Q E: 飛ぶ (Shift: 速く)
//   中ボタンドラッグ    スライド (絵がマウスに付いてくる)
//   ホイール            近づく / 遠ざかる
//   Alt + 左ドラッグ    見ている点のまわりを回る
//   F                   選んだエンティティに寄る
//   左クリック          マウスの下のエンティティを選ぶ (何も無ければ選択なし)
//
// 2D (上の帯の 3D / 2D): 同じシーンを正面 (+Z を向く: X が右、Y が上) から平行投影で見る。奥へ
// 行っても狭まらない。回さない - 右 / 中ボタン / Alt + 左のドラッグでずらし、ホイールで見える大きさを
// 変える (マウスの下の点はそこに残る)。格子は XY の面。3D と 2D はそれぞれのカメラを覚える。
//
// 選んだエンティティにはギズモがある (3D 空間の space3d::gizmo): 矢印 / 輪 / 箱をドラッグして
// 動かし、回し、拡大縮小する - 選んだエンティティすべてに効き、ドラッグごとに Undo は 1 つ。
// W / E / R か左上の列でツールを選び、X (か上の帯) でその物自身の軸かワールドの軸を、Z (か帯)
// でそれぞれ自分の場所か、全体の真ん中のまわり (中心: ギズモはそこ) を選ぶ。回転には、目の
// 方を向く外側の輪と、球の中の自由な回転もある。Ctrl で刻みで動く (その大きさと「常に刻み」
// は、帯の 刻み の箱)。ドラッグ中に Esc を押すとすべて元に戻る。カメラとツールと刻みは
// UserSettings に残る。
//
// カメラとライト (Camera.h / Light.h) は線付きの印で出る (カメラが見るもの、ライトが向かう所)。
// 選んだカメラの絵は右下に小さく出る。ライトがシーンを照らす (無ければ、上からの白い光が 1 つ)。
// ゲームビュー (SceneViewHost::game) は、ゲーム設定の 最初のカメラ 越しの絵。
//
// 3D 空間のレンダラーが、パネルに出す絵に描く (Direct3D と Direct2D は 1 つの GPU を共有する)。

#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/space3d/runtime/Reflections.h"

#include <memory>
#include <optional>
#include <string>

namespace rm::game_x_3d {

std::unique_ptr<game_production::SceneView> CreateSceneView3D();

// 開いているシーンビュー (ゲームビューでない) が撮り終えた、エンティティ `entity` の反射プローブの絵 (インスペクターの
// 「焼いてファイルに保存」)。シーンビューが無い・まだ撮っていない: nullopt と *error (日本語)。
std::optional<space3d::ProbeFile> ReadSceneProbe(int entity, std::string* error);

}  // namespace rm::game_x_3d
