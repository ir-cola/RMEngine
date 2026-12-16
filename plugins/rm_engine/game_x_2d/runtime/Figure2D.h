#pragma once
// ゲーム制作 × 2D - 図形として描くエンティティ (docs/NEXT_DESIGN.md 3-c。2026-12-11)。場所は Transform 2D が決める。
// 形の点は space2d の Figure.h の 1 か所 (コライダー (2D) の「図形に合わせる」も同じ点で当たる)。スプライトと同じ
// 並び (奥から手前) に入るので、スプライトとの前後は 並び順 で決まる。

#include "core/reflect/Reflect.h"
#include "rm_engine/space2d/runtime/Figure.h"

#include <vector>

namespace rm::game_x_2d {

RM_ENUM(Label="図形")
enum class FigureShape {
    RM_ITEM(Label="長方形") Rect,
    RM_ITEM(Label="円") Circle,
    RM_ITEM(Label="直角三角形") RightTriangle,
    RM_ITEM(Label="半円") SemiCircle,
    RM_ITEM(Label="台形") Trapezoid,
    RM_ITEM(Label="凸の多角形") Polygon,
};

RM_STRUCT(Label="図形 (2D)")
struct Figure2D {
    RM_PROPERTY(Edit, Label="形", Tooltip="直角三角形は直角が左下 (向きは Transform 2D の回転と、負の大きさで鏡に映して変えます)。半円は平らな辺が下")
    FigureShape shape = FigureShape::Rect;
    RM_PROPERTY(Edit, Label="幅と高さ", Tooltip="幅と高さ (Transform 2D の大きさを掛けます)。半円: 元の円の幅と高さ (半円の高さはその半分)。台形: 下の辺と高さ", Min=0.001, Max=100000, ShowIf="shape=Rect|Circle|RightTriangle|SemiCircle|Trapezoid")
    Vec2 size{1, 1};
    RM_PROPERTY(Edit, Label="分ける数", Tooltip="半円の弧を何本の辺にするか (円はその 2 倍)。多いほど丸い", Min=8, Max=64, ShowIf="shape=Circle|SemiCircle") int segments = 24;
    RM_PROPERTY(Edit, Label="上の辺の割合", Tooltip="上の辺の長さ ÷ 下の辺の長さ (0: 三角形、1: 平行四辺形)", Min=0, Max=1, Step=0.01, ShowIf="shape=Trapezoid") float topRatio = 0.5f;
    RM_PROPERTY(Edit, Label="上の辺のずれ", Tooltip="上の辺を右へずらす量 (下の辺の長さに対する割合。0: 左右対称)", Min=-0.5, Max=0.5, Step=0.01, ShowIf="shape=Trapezoid") float topShift = 0.f;
    RM_PROPERTY(Edit, Label="点", Tooltip="エンティティから見た点 (Transform 2D の大きさを掛けます)。へこんだ点は使いません (全部を包む凸の形になります)", ShowIf="shape=Polygon")
    std::vector<Vec2> points{{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.2f}, {0.f, 0.5f}, {-0.5f, 0.2f}};
    RM_PROPERTY(Edit, Label="塗りの色", Min=0, Max=1) Color color{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="縁の色", Min=0, Max=1) Color edgeColor{0, 0, 0, 1};
    RM_PROPERTY(Edit, Label="縁の太さ", Tooltip="平面の単位で (0: 縁なし)。Transform 2D の大きさも掛かります", Min=0, Max=100, Step=0.01) float edgeWidth = 0.f;
    RM_PROPERTY(Edit, Label="並び順", Tooltip="Transform 2D の並び順が同じ物の中で、大きいほど手前に描きます (スプライトと同じ)", Min=-100000, Max=100000) int order = 0;
};

inline space2d::FigureKind KindOf(FigureShape s) {
    switch (s) {
        case FigureShape::Rect: return space2d::FigureKind::Rect;
        case FigureShape::Circle: return space2d::FigureKind::Circle;
        case FigureShape::RightTriangle: return space2d::FigureKind::RightTriangle;
        case FigureShape::SemiCircle: return space2d::FigureKind::SemiCircle;
        case FigureShape::Trapezoid: return space2d::FigureKind::Trapezoid;
        case FigureShape::Polygon: return space2d::FigureKind::Polygon;
    }
    return space2d::FigureKind::Rect;
}

// 図形の点 (エンティティの空間。`scale`: 符号付きの大きさを点に掛ける。描く側は 1、物理は Transform の大きさ)。
inline std::vector<Vec2> OutlineOf(const Figure2D& f, Vec2 scale = {1, 1}, bool* concaveDropped = nullptr) {
    space2d::FigureParams p;
    p.size = f.size;
    p.segments = f.segments;
    p.topRatio = f.topRatio;
    p.topShift = f.topShift;
    p.points = f.points;
    return space2d::FigureOutline(KindOf(f.shape), p, scale, concaveDropped);
}

}  // namespace rm::game_x_2d
