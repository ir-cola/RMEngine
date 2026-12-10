#pragma once
// ゲーム UI - 画面ではない所に置くキャンバス (3D の世界の UI: HP バー・名札。置くのはつなぎ「ゲーム UI × 3D」。
// docs/WORLD_UI.md)。ゲーム UI は空間を知らない: 置くプラグインが kUiPlacePoint に、どのキャンバスを持つか (owns) と、
// マウスの下にどの板のどこがあるか (hits) を差し出す。ゲーム UI は
//
//   画面に描くとき (UiScreenDraw)   持たれたキャンバスを描かない (置く側が自分で描く: 同じ UiRenderer で)
//   ゲームが動く間 (UiService)      持たれたキャンバスを画面ではない場所 (PlacedOrigin) に並べ、マウスがその板の上に
//                                   あれば、マウスの点をその場所の点に直してボタンに渡す (PointerInTree)
//   UI タブ                         持たれたキャンバスを、基準の解像度の形のまま画面の真ん中に (CardsOf)
//
// 純粋 (描画も GPU も無い)。tests/TestWorldUi.cpp でテストする。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"

#include <cstdint>
#include <span>
#include <vector>

namespace rm::game_ui {

// RuntimeRegistry の口: 中身は UiPlaceInfo (static)。
inline constexpr char kUiPlacePoint[] = "rm_engine.game_ui.place";

struct UiPlaceFrame {
    const game_production::Scene& scene;
    uint64_t camera = 0;   // ゲームが見ているエンティティ (PlayFrame::camera)
    Vec2 screen{1280, 720};  // ゲームの画面 (DIP)
    Vec2 pointer{0, 0};      // その上のマウス (DIP)
};

// マウスを通る光線が板 (の平面) に当たった所。
struct UiPlaceHit {
    int canvas = 0;
    Vec2 at{0, 0};         // 板の上の点 (キャンバスの単位: 0, 0 .. 基準の解像度。外もありうる)
    float distance = 0;    // カメラからの距離 (近い板が先にマウスを受ける)
    bool inside = false;   // 板の中 (外: 押したまま動かしているスライダーなどのためだけ)
    bool hidden = false;   // 手前の物に隠れている (隠れ方が「いつも一番手前」でないとき): 押せない
};

struct UiPlaceInfo {
    // このキャンバスは置く側が持つ (画面に描かない)。
    bool (*owns)(const game_production::SceneEntity& canvas) = nullptr;
    // マウスを通る光線が当たる板を `out` に足す (順は何でもよい)。null: マウスで触れない。
    void (*hits)(const UiPlaceFrame& f, std::vector<UiPlaceHit>& out) = nullptr;
};

// `registry` の置くプラグインのどれかが持つキャンバス。registry が null: いつも false。
bool PlacedElsewhere(const RuntimeRegistry* registry, const game_production::SceneEntity& canvas);
// 置くプラグインが持つキャンバスを画面ではない場所へ (マウスで触る木。UiService)。置くプラグインが無い: owns が null。
UiElsewhere ElsewhereOf(const RuntimeRegistry* registry);
// 置くプラグインが持つキャンバスを並べない (画面に描くとき: UiScreenDraw)。
UiElsewhere ScreenOnly(const RuntimeRegistry* registry);
// UI タブとその計算 (アンカーを変えたとき): 持たれたキャンバスを、基準の解像度の形のまま、画面 `screen` の真ん中に
// 画面の 9 割に入る大きさ (4 倍まで) で。
UiElsewhere CardsOf(const RuntimeRegistry* registry, Vec2 screen);
// マウスを通る光線が当たる板 (置くプラグイン全部の。近い順)。
std::vector<UiPlaceHit> PlaceHits(const RuntimeRegistry* registry, const UiPlaceFrame& f);

// マウスの点 (画面の DIP) を、`tree` (ElsewhereOf で並べた木) の点に直す。
//   `held` (押したまま動かしている物のキャンバス: 0 でない) の板に当たっていれば、板の外でもその板の点
//   画面の UI がそこでマウスを受ける (TopAt) ならそのまま
//   近い板から順に、隠れていない板の中で、その点でマウスを受ける物がある最初の板の点 (PlacedOrigin + 板の点)
//   どれも無ければそのまま (画面の何も無い所)
Vec2 PointerInTree(const UiTree& tree, Vec2 screenPointer, std::span<const UiPlaceHit> hits, int held = 0);

}  // namespace rm::game_ui
