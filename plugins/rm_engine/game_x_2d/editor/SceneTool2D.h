#pragma once
// 2D のシーンビューに、ほかのプラグインが道具を足す口 (タイルマップの 筆・四角・消しゴム・スポイト)。
// 道具は左上の帯の、移動 / 回転 / 拡大縮小の隣に正方形のボタンで並ぶ (使えるとき = Available だけ)。
// 道具を選んでいる間は、左ボタンは道具のもの (選ぶ・ギズモ・物のドラッグはしない)。右 / 中ドラッグと
// ホイールは今のまま (動かす・近づく)。W / E / R か Esc で移動の道具に戻る。Play 中は WorksWhilePlaying の
// 道具だけ出す (遊びながら置く: 書き換えは SceneViewHost::playComponent で、Undo には積まない)。
//
//   // プラグインの RegisterEditor で:
//   static const game_x_2d::SceneTool2DInfo kTool{&CreateMyTool};
//   registry.Contribute(game_x_2d::kSceneTool2DPoint, kTool);
//
// 編集は道具が自分で Undo に積む (憲法 7: 1 回のドラッグ = 1 件)。
//
// ボタンで選ばなくても働く道具 (道の点: 選んだ道の点の上でだけ左ボタンを取る。2026-12-08): Available の間、ほかの道具を
// 選んでいなければ毎フレーム Watch を呼ぶ。道具は印の線を足し、マウスの下に自分の印がある (かドラッグ中) なら true を
// 返す。true のフレームは、左ボタンが Input(f, kWatchMode) に渡り、選ぶ・ギズモ・物のドラッグはしない。

#include "editor/widgets/Widgets.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace rm::game_x_2d {

inline constexpr char kSceneTool2DPoint[] = "rm_engine.game_x_2d.scene_tool";

// 帯のボタン 1 つ = 道具の 1 つの使い方 (筆・四角 …)。
struct SceneTool2DButton {
    editor::w::Icon icon = editor::w::Icon::Brush;
    const wchar_t* tooltip = nullptr;  // TrKey の文字列 (キーも書く: 「筆 (B)」)
    ui::Key key = ui::Key::None;       // これで選ぶ (None: キーなし)
    bool toggle = false;               // 使い方を選ぶのではなく、入り切りする (ランダム)。IsOn / Toggle
};

// 道具が毎フレーム受け取るもの。
struct SceneTool2DFrame {
    ui::Context& c;
    ui::Rect view;  // シーンビューの四角
    game_production::SceneViewHost& host;
    const space2d::Camera2D& camera;
    std::span<const Placed2D> placed;
    const ImageLookup2D& images;
    bool hovered = false;  // マウスがビューの上 (帯の上ではない)
};

class SceneTool2D {
public:
    virtual ~SceneTool2D() = default;
    // 今使えるか (タイルの層を選んでいる)。使えないときはボタンを出さない。
    virtual bool Available(const game_production::SceneViewHost& host) const = 0;
    virtual std::span<const SceneTool2DButton> Buttons() const = 0;
    // 選んでいる間、毎フレーム (`mode` = 押したボタンの番号)。左ボタンとキー (B などを除く) を受け取る。
    virtual void Input(const SceneTool2DFrame& f, int mode) = 0;
    // 絵の上に重ねる物 (置く前の絵・マスの枠)。平面の上の物で、全部の物の後に描く。
    virtual void Draw(const SceneTool2DFrame& f, int mode, std::vector<space2d::SpriteDraw>& sprites, std::vector<space2d::Line2D>& lines) = 0;
    // ドラッグ中か (その間はビューのキー (W / E / R / F …) を使わない)。
    virtual bool Busy() const = 0;
    // 道具をやめる (別の道具・使えなくなった): ドラッグ中なら元に戻して、何も積まない。
    virtual void Cancel(game_production::SceneViewHost& host) = 0;
    // 入り切りのボタン (toggle) の今の状態と、押されたとき。
    virtual bool IsOn(int button) const {
        (void)button;
        return false;
    }
    virtual void Toggle(int button) { (void)button; }
    // Play 中も使えるか。
    virtual bool WorksWhilePlaying() const { return false; }
    // 編集中のビューで、自分で動く絵を動かして見せるか (道具の入り切りのボタン)。
    virtual bool AnimatesPreview() const { return false; }
    // ほかの所 (パネル) が頼んだ、道具の切り替え。返したら 1 回で終わり。
    virtual std::optional<int> Requested() { return std::nullopt; }
    // ボタンで選ばなくても働く道具 (上の説明): 印の線を `lines` に足し (全部の物の上に)、左ボタンを取るなら true。
    // f.hovered は、ほかのドラッグ (ずらす・ギズモ・物のドラッグ) の間は false。既定: 何もしない。
    virtual bool Watch(const SceneTool2DFrame& f, std::vector<space2d::Line2D>& lines) {
        (void)f;
        (void)lines;
        return false;
    }
};

// Watch が左ボタンを取ったフレームに Input へ渡す `mode` (ボタンの番号ではない)。
inline constexpr int kWatchMode = -1;

struct SceneTool2DInfo {
    std::unique_ptr<SceneTool2D> (*create)() = nullptr;
};

// 2D のシーンビューに、ほかのプラグインが半透明の面を塗る口 (ナビ × 2D: 焼いたナビメッシュ 2D)。
// 編集中も Play 中も、シーンビューだけ (ゲームビューと書き出したゲームには出ない)。
inline constexpr char kSceneFill2DPoint[] = "rm_engine.game_x_2d.scene_fill";
struct SceneFill2DInfo {
    void (*collect)(editor::SoftwareHost& host, const game_production::Scene& scene, std::span<const int> selection,
                    std::vector<space2d::Fill2D>& out) = nullptr;
};

}  // namespace rm::game_x_2d
