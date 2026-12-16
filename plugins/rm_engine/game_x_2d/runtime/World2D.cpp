#include "rm_engine/game_x_2d/runtime/World2D.h"

#include "rm_engine/game_x_2d/runtime/Figure2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/space2d/runtime/Atlas.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace rm::game_x_2d {

std::vector<Placed2D> PlaceScene(const game_production::Scene& scene, const ImageLookup2D& images) {
    const std::string transformType = reflect::TypeOf<space2d::Transform2D>().name, spriteType = reflect::TypeOf<Sprite>().name,
                      cameraType = reflect::TypeOf<Camera2D>().name, figureType = reflect::TypeOf<Figure2D>().name;
    std::vector<Placed2D> out;
    struct Parent {
        space2d::Mat3 world;
        int order = 0;
    };
    std::unordered_map<int, Parent> parents;  // 親は TreeOrder で子より先に来る
    parents.reserve(scene.Entities().size());  // (毎フレーム、物の数だけ足す: 途中で作り直さない)
    out.reserve(scene.Entities().size());
    size_t index = 0;
    for (const auto& t : scene.TreeOrder()) {
        const auto& e = *t.entity;
        const auto it = parents.find(e.data.parent);
        const Parent parent = it != parents.end() ? it->second : Parent{};
        const game_production::Component* comp = e.FindComponent(transformType);
        if (!comp || !comp->Known()) {
            parents[e.data.id] = parent;  // 自分の場所を持たない: 子は親についていく
            ++index;
            continue;
        }
        const auto& tr = *static_cast<const space2d::Transform2D*>(comp->value.Get());
        Placed2D p;
        p.id = e.data.id;
        p.parentWorld = parent.world;
        p.world = space2d::WorldMatrix(parent.world, tr);
        p.order = parent.order + tr.order;
        p.tree = index++;
        p.active = t.activeInHierarchy;
        parents[e.data.id] = {p.world, p.order};
        if (const game_production::Component* cc = e.FindComponent(cameraType); cc && cc->Known()) {
            p.camera = *static_cast<const Camera2D*>(cc->value.Get());
        }
        if (const game_production::Component* sc = e.FindComponent(spriteType); sc && sc->Known()) {
            const auto& sp = *static_cast<const Sprite*>(sc->value.Get());
            p.sprite = true;
            p.subOrder = sp.order;
            p.ySort = sp.ySort;
            p.draw.world = p.world;
            p.draw.color = sp.color;
            p.draw.flipX = sp.flipX;
            p.draw.flipY = sp.flipY;
            const Image2D* img = images ? images(sp.image) : nullptr;
            p.draw.crisp = sp.crisp || (img && img->sharp);  // スプライト自身の設定、または画像の取り込みの設定
            if (img && img->bitmap) {
                p.draw.image = img->bitmap;
                // アトラスのセル (ビットマップのピクセル)。平面での大きさはファイルのピクセル数から決める
                // (縮小したビットマップでも、スプライトの大きさは変わらない)。
                const D2D1_SIZE_U px = img->bitmap->GetPixelSize();
                p.draw.part = space2d::CellOf(px.width, px.height, sp.columns, sp.rows, sp.cell);
                const space2d::PixelRect file = space2d::CellOf(img->width, img->height, sp.columns, sp.rows, sp.cell);
                const float ppu = std::max(sp.pixelsPerUnit, 0.01f);
                p.draw.size = {static_cast<float>(file.w) / ppu, static_cast<float>(file.h) / ppu};
            }
        } else if (const game_production::Component* fc = e.FindComponent(figureType); fc && fc->Known()) {
            // 図形 (2D): スプライトと同じ並びに入る (スプライトもあるときはスプライト)。
            const auto& fig = *static_cast<const Figure2D*>(fc->value.Get());
            p.draw.polygon = OutlineOf(fig);
            if (!p.draw.polygon.empty()) {
                p.sprite = true;
                p.subOrder = fig.order;
                p.draw.world = p.world;
                p.draw.color = fig.color;
                p.draw.edge = fig.edgeColor;
                p.draw.edgeWidth = fig.edgeWidth;
                // 囲む箱 (中心が原点: 画面の外か・クリックで選ぶ)。縁の太さの半分だけ外へ。
                float hx = 0, hy = 0;
                for (const Vec2& q : p.draw.polygon) hx = std::max(hx, std::fabs(q.x)), hy = std::max(hy, std::fabs(q.y));
                p.draw.size = {(hx + fig.edgeWidth * 0.5f) * 2, (hy + fig.edgeWidth * 0.5f) * 2};
            }
        }
        if (p.ySort) {  // 足元 = 絵の四隅の一番下
            const Vec2 half{p.draw.size.x * 0.5f, p.draw.size.y * 0.5f};
            Vec2 k[4];
            space2d::PlacedBoxCorners(p.world, {-half.x, -half.y}, half, k);
            p.footY = std::min({k[0].y, k[1].y, k[2].y, k[3].y});
        }
        out.push_back(std::move(p));
    }
    return out;
}

const Placed2D* FindPlaced(std::span<const Placed2D> placed, int id) {
    for (const Placed2D& p : placed) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

void WorldDrawers2D::Sync(const RuntimeRegistry& registry) {
    if (made_) return;
    made_ = true;
    for (const auto& d : registry.Contributions<WorldDraw2DInfo>(kWorldDraw2DPoint)) {
        if (d.item->create) {
            if (auto made = d.item->create()) drawers_.push_back(std::move(made));
        }
    }
}

void CollectDraws(const WorldDraw2DFrame& f, std::span<const std::unique_ptr<WorldDrawer2D>> drawers, std::vector<Drawn2D>& out) {
    std::vector<Drawn2D> all;
    for (const Placed2D& p : f.placed) {
        if (!p.sprite || (f.game && !p.active)) continue;  // オフ: ゲームには出ない
        Drawn2D d;
        d.draw = p.draw;
        if (!p.active) {  // オフ: シーンビューでは薄く
            d.draw.color = d.draw.color.Alpha(d.draw.color.a * 0.35f);
            d.draw.edge = d.draw.edge.Alpha(d.draw.edge.a * 0.35f);
        }
        d.key = DrawKeyOf(p);
        d.entity = p.id;
        all.push_back(d);
    }
    for (const auto& drawer : drawers) drawer->Collect(f, all);
    std::vector<space2d::DrawKey> keys;
    keys.reserve(all.size());
    for (const Drawn2D& d : all) keys.push_back(d.key);
    out.clear();
    out.reserve(all.size());
    for (const size_t i : space2d::DrawOrder(keys)) out.push_back(all[i]);
}

}  // namespace rm::game_x_2d
