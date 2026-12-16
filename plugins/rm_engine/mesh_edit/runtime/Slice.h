#pragma once
// 形の加工 - 形 (MeshData) を刃で 2 つに斬る (設計 docs/SLICE.md 3 章)。モデリングのソフトのナイフ・二等分と、
// ゲームの「斬れる」(つなぎ ゲーム制作 × 形の加工) が同じ計算を使う。純粋 - tests/TestMeshEdit.cpp でテストする。
//
// 刃 (Blade): 刃の面の上の線を、刃の向きに伸ばした面。線が直線 = まっすぐ、折れ線 = くの字、細かい折れ線 = 波・弧。
//   枠: 原点 origin・線の進む向き across (u)・表の向き normal (v)・伸ばす向き depth = across × normal (w)。
//   線は (u, v) の点の並びで、u が増える順 (u について 1 つの値: v = f(u))。両端の外は端の線をまっすぐ伸ばす。
//   どちら側か: v > f(u) が表 (front)、それ以外が裏 (back)。
//
// 斬り方:
//   1 線の折れ目 (内側の点) ごとに、u = 折れ目の面で三角形を分ける (見た目は変わらない: 頂点の値は辺の間で混ぜる)。
//      これで、どの三角形も刃の 1 つの平らな部分の中にある
//   2 頂点ごとに d = v - f(u)。0 にとても近いものは表へ少しずらす (刃の上にちょうど乗った頂点で壊れない)
//   3 d の符号が違う辺に新しい頂点を作り (位置・法線・UV を間で混ぜる)、三角形を表と裏に分ける
//   4 切り口の辺を輪につなぎ、広げた 2D (横 = 線に沿った長さ s・縦 = w) で穴のある多角形として三角形に分け (Polygon.h)、
//      折れ目で分けて元の折れた面へ戻す = ふた。ふたは別のパーツ (マテリアル capMaterial) で、表のふたは裏を向く
//   5 輪がつながらない (閉じていない形・穴の開いたモデル) ときは、ふたを作らない (capped = false)
// 骨 (skin)・ブレンドシェイプ・クリップは斬った形に残さない (骨で動く物は斬らない: SLICE.md 0 章)。

#include "base/Math.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/Mesh.h"

#include <optional>
#include <string>
#include <vector>

namespace rm::mesh_edit {

struct Blade {
    Vec3 origin{0, 0, 0};
    Vec3 across{1, 0, 0};  // u の向き (長さは問わない)
    Vec3 normal{0, 1, 0};  // v の向き = 表 (across に直交でなくてよい: 直交にして使う)
    std::vector<Vec2> line;  // (u, v) の点。2 点より少ない: まっすぐ (v = 0)。u が増える順でない点は捨てる
};

// 刃の形 (ゲームの部品・スクリプト・エディターの試し斬りが選ぶ。部品「刃」の欄にそのまま出す)。
RM_ENUM(Label="刃の形")
enum class BladeShape {
    RM_ITEM(Label="まっすぐ") Straight,
    RM_ITEM(Label="くの字") Bent,  // 線の bendAt の所で bendAngle 度曲がる (表の側へ +)
    RM_ITEM(Label="波") Wave,      // 高さ (山から谷まで) と波の数
    RM_ITEM(Label="弧") Arc,       // 真ん中が表へ膨らむ高さ
};

RM_STRUCT(Label="刃の形")
struct BladeParams {
    RM_PROPERTY(Edit, Label="形") BladeShape shape = BladeShape::Straight;
    RM_PROPERTY(Edit, Label="線の長さ", Tooltip="くの字・波・弧を作る幅 (m)。その外はまっすぐ伸ばすので、物はいつも全部斬れます", Min=0.01, Max=10000)
    float length = 1;
    RM_PROPERTY(Edit, Label="曲がる角度 (度)", Tooltip="+ で表 (緑の矢印) の側へ曲がります", Min=-80, Max=80, ShowIf="shape=Bent") float bendAngle = 45;
    RM_PROPERTY(Edit, Label="曲がる場所", Tooltip="線の始めから 0 .. 1", Min=0, Max=1, Step=0.01, ShowIf="shape=Bent") float bendAt = 0.5f;
    RM_PROPERTY(Edit, Label="高さ", Tooltip="波: 山から谷まで / 弧: 真ん中の膨らみ (m。線の長さの半分まで)", Min=0, Max=5000, ShowIf="shape=Wave|Arc")
    float height = 0.1f;
    RM_PROPERTY(Edit, Label="波の数", Min=1, Max=32, ShowIf="shape=Wave") int waves = 2;
    RM_PROPERTY(Edit, Label="分ける数", Tooltip="波 1 つ・弧を何本の直線にするか (多いほどなめらか・重い)", Min=2, Max=64, ShowIf="shape=Wave|Arc") int segments = 12;
};

// `p` の形の線 ((u, v) の点。u が増える順で、u = -length/2 .. length/2)。まっすぐは 2 点。
std::vector<Vec2> BladeLine(const BladeParams& p);

// ふたに足すマテリアルの名前 (斬ったかけらをまた斬るとき、ゲームはこの名前のマテリアルをふたに使う)。
inline constexpr const char* kCapMaterialName = "切り口";

struct SliceOptions {
    bool cap = true;         // 閉じた形ならふたを作る
    int capMaterial = -1;    // ふたのマテリアルの番号 (-1: マテリアルの最後に足す)。マテリアルより大きい番号は、そこまで足す
    float capUvScale = 1;    // ふたの UV: 形の空間の長さ 1 で UV 1
};

struct SliceResult {
    space3d::MeshData front, back;  // 表側・裏側 (cut が false なら空)
    bool cut = false;               // 両側に形がある (刃が形を通った)
    bool capped = false;            // ふたを作れた
    int capMaterial = -1;           // ふたのマテリアルの番号 (ふたが無くても決めた番号)
    std::string problem;            // ふたを作れなかった理由など (日本語。ログ用。空: なし)
};

// 点 `p` が刃のどちら側か: v - f(u) (+: 表・- または 0: 裏)。子の物をどちらのかけらに付けるか決めるのに使う。
float SideOf(const Blade& blade, Vec3 p);

// `mesh` を `blade` で斬る。斬れない (刃が形の外・三角形が無い) ときは cut = false。
SliceResult Slice(const space3d::MeshData& mesh, const Blade& blade, const SliceOptions& options = {});

// --- 測る (テスト・重さを分ける) -------------------------------------------------------------------
// 閉じた形の体積 (三角形の表が外向きなら +)。閉じていない形では意味の無い値。
float Volume(const space3d::MeshData& mesh);
// 位置が同じ頂点を 1 つと見て、どの辺も逆向きの辺とちょうど組になる (閉じた形)。
bool Closed(const space3d::MeshData& mesh);
// 境界の箱の中心を原点に動かす (頂点と境界)。動かした量 (元の空間での中心) を返す。
Vec3 Recenter(space3d::MeshData& mesh);

}  // namespace rm::mesh_edit
