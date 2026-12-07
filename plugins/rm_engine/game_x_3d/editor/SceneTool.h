#pragma once
// ゲーム制作 × 3D - 3D のシーンビューのマウスを受ける道具 (エディターだけ。docs/TERRAIN.md 3 章の口 scene_tool)。
// 今使っているのは地形の筆 (ゲーム制作 × 地形: 「地形」タブで道具を選んでいる間)。ゲーム制作 × 3D は中身を知らない。
//
// 道具が Active を返している間 (止まっているシーンビューだけ: Play・ゲームビュー・真上の地図では聞かない)、シーンビューは
//   - 左ボタン (Alt なし) を道具に渡す: 選ぶ・ギズモ・クリックで選ぶ はしない (ギズモも出さない)
//   - 右 / 中ドラッグ・ホイール・右ドラッグ中の W A S D はいつもどおりカメラ。Alt + 左ドラッグも回る
//   - 左の列の 選択・移動・回転・拡縮 のボタンと Q / W / E / R は、道具をやめる (Leave)
//   - 毎フレーム、マウスの下の光線を渡し (Input)、道具が返す線 (筆の輪: Lines) を全部の物の上に描く (隠れた所は薄く)。
//     道具の説明 (Hint) を絵の左上に出す
//   - 道具が使えなくなった (Play が始まった・タブで道具を外した) とき、押している途中なら Cancel
//
// 印の上でだけ働く道具 (道の点: 選んだ道の点の上でだけ左ボタンを取り、ほかの所ではいつもの選ぶ・ギズモ。2026-12-08):
// Active を尋ねる前に、毎フレーム Watch を呼ぶ (Active でなくても。止まっているシーンビューだけ)。道具はそこで印の線を
// 足し、マウスの下に自分の印があるかを覚えて、その間だけ Active を返す。
//
//   // コネクターの editor/Connector.cpp で:
//   static const game_x_3d::SceneToolInfo kTool{&CreateMyTool};
//   registry.Contribute(game_x_3d::kSceneToolPoint, kTool);
//
// 編集は道具が自分で Undo に積む (憲法 7: 押してから離すまでで 1 件)。

#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/View.h"
#include "ui/Context.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rm::game_x_3d {

// PluginRegistry の口: 中身は SceneToolInfo (static)。
inline constexpr char kSceneToolPoint[] = "rm_engine.game_x_3d.scene_tool";

// 道具が毎フレーム受け取るもの。
struct SceneToolFrame {
    ui::Context& c;
    ui::Rect view;  // シーンビューの絵の四角
    game_production::SceneViewHost& host;
    std::optional<space3d::Ray> ray;  // マウスの下の光線 (ワールド)。作れない: nullopt
    // エンティティのワールドの行列 (親も含む。Transform が無い・オフ: null)。
    std::function<const space3d::Mat4*(int entity)> world;
    // ワールドの点の、画面の上の場所 (DIP。目の後ろ: nullopt)。印の上にマウスがあるかを画面の距離で決めるため。
    std::function<std::optional<Vec2>(const Vec3& point)> toScreen;
    bool hovered = false;  // マウスがビューの絵の上 (帯・左の列・プレビューの上ではない)
    bool pressed = false;   // 左ボタンをこのフレームに押した (ビューの絵の上で、Alt なし)
    bool held = false;      // 押してから、まだ離していない (このフレームに押したときも)
    bool released = false;  // このフレームに離した
    bool escape = false;    // Esc (ビューの上か、押している間)
    bool shift = false, ctrl = false;
    float dt = 0;  // 前のフレームからの秒 (0.1 まで)
};

class SceneTool {
public:
    virtual ~SceneTool() = default;
    // 今シーンビューの左ボタンをこの道具が受けるか。
    virtual bool Active(const game_production::SceneViewHost& host) const = 0;
    // 毎フレーム、Active を尋ねる前に (Active でなくても。止まっているシーンビューだけ): 選んでいる物の印を `out` に
    // 足し (Lines と同じく全部の物の上に)、マウスの下に自分の印があるかを覚えて Active に使う。f.pressed / held /
    // released は false (ボタンは Input で受ける)。ほかのドラッグ (見回す・ギズモ) の間は f.hovered も false。既定: 何もしない。
    virtual void Watch(const SceneToolFrame& f, std::vector<space3d::LineVertex>& out) {
        (void)f;
        (void)out;
    }
    // Active の間、毎フレーム。
    virtual void Input(const SceneToolFrame& f) = 0;
    // 絵に重ねる線 (2 つで 1 組。ワールド)。全部の物の上に描く (隠れた所は薄く)。
    virtual void Lines(const SceneToolFrame& f, std::vector<space3d::LineVertex>& out) = 0;
    // 絵の左上に出す説明 (画面の言葉。空: 出さない)。
    virtual std::wstring Hint(const game_production::SceneViewHost& host) const {
        (void)host;
        return {};
    }
    // 押している途中か (その間はビューのキー Q / W / E / R / F … を使わない)。
    virtual bool Busy() const = 0;
    // 押している途中なら元に戻す (何も積まない)。道具は選んだまま。
    virtual void Cancel(game_production::SceneViewHost& host) = 0;
    // 道具をやめる (Cancel して、Active が false になる)。
    virtual void Leave(game_production::SceneViewHost& host) = 0;
};

struct SceneToolInfo {
    std::unique_ptr<SceneTool> (*create)() = nullptr;
};

}  // namespace rm::game_x_3d
