#pragma once
// つなぎ ドット絵 × 2D - ゲームの設定の欄「ドットの画面」(docs/NEXT_DESIGN.md 8-b)。ゲーム全体で 1 つ
// (game_production の GameSettingParts: ゲームの設定の窓の「ゲーム設定」のタブ、2D のゲームでだけ出る)。
// 「ドットの画面で描く」をオンにすると、2D のゲームの絵 (書き出したゲームとエディターのゲームビュー) を
// 幅 x 高さ の小さな画面に描いてから、ぼかさずに広げる。MakePixelView がこの値から描き方を決める (純粋)。

#include "core/reflect/Reflect.h"
#include <optional>

namespace rm::game_x_2d {
struct PixelView2DAsk;  // (PixelView2D.h: Direct2D の見出しを持ち込まないよう、ここでは名前だけ)
struct PixelView2D;
struct Sprite;
struct Camera2D;
}  // namespace rm::game_x_2d

namespace rm::pixel_art_x_2d {

RM_ENUM(Label="広げ方")
enum class PixelFit {
    RM_ITEM(Label="整数倍 (余りのふちは黒)") Integer,
    RM_ITEM(Label="画面いっぱい (縦横の比は保つ)") Fill,
};

RM_STRUCT(Label="ドットの画面")
struct PixelScreen {
    RM_PROPERTY(Edit, Label="ドットの画面で描く", Tooltip="2D のゲームの絵を、下の幅と高さの小さな画面に描いてから、ぼかさずに広げます (ピクセルの大きさがそろい、にじまない)")
    bool enabled = false;
    RM_PROPERTY(Edit, Label="幅 (ピクセル)", Tooltip="小さな画面の横のピクセル数 (例 320)", Min=16, Max=4096) int width = 320;
    RM_PROPERTY(Edit, Label="高さ (ピクセル)", Tooltip="小さな画面の縦のピクセル数 (例 180)。カメラ (2D) の「見える大きさ」の分がこの高さに映ります", Min=16, Max=4096) int height = 180;
    RM_PROPERTY(Edit, Label="1 単位のピクセル数", Tooltip="絵の何ピクセルを平面の 1 単位にするか。スプライトの「1 単位のピクセル数」をこれにそろえると、絵の 1 ピクセルが同じ大きさで映ります", Min=1, Max=1024)
    float pixelsPerUnit = 16.f;
    RM_PROPERTY(Edit, Label="広げ方", Tooltip="整数倍: ピクセルがどれも同じ大きさ (窓の余りは黒いふち)。画面いっぱい: ふちは出にくいが、ピクセルの大きさが少しそろわない") PixelFit fit = PixelFit::Integer;
    RM_PROPERTY(Edit, Label="ピクセルの大きさをそろえる", Tooltip="カメラの見える大きさを少し丸めて、絵の 1 ピクセルが小さな画面のちょうど整数個 (または 1/整数) のピクセルになるようにします")
    bool uniformPixels = true;
    RM_PROPERTY(Edit, Label="ピクセルに合わせる", Tooltip="描くときだけ、物とカメラの位置を小さな画面のピクセルの格子にそろえます (ちらつき・ゆがみを無くす。動きの計算は滑らかなまま)")
    bool snap = true;
};

// `screen` の値で、ゲーム制作 × 2D に答える描き方 (オフ・値が無い: nullopt)。純粋 - tests/TestPixelArt.cpp。
std::optional<game_x_2d::PixelView2D> PixelViewOf(const PixelScreen& screen, const game_x_2d::PixelView2DAsk& ask);

// エディターが新しく足したスプライト・カメラ (2D) の始めの値 (8-b「新しいスプライトの既定」)。「ドットの画面で描く」が
// オフなら何もしない。オン: スプライトは「くっきり」で、1 単位のピクセル数をそろえる。カメラは小さな画面の高さが
// ちょうど映る見える大きさ (高さ / (2 x 1 単位のピクセル数))。純粋 - tests/TestPixelArt.cpp。
void NewSpriteFor(const PixelScreen& screen, game_x_2d::Sprite& sprite);
void NewCameraFor(const PixelScreen& screen, game_x_2d::Camera2D& camera);

}  // namespace rm::pixel_art_x_2d
