#include "rm_engine/game_ui/runtime/UiPlace.h"

#include <algorithm>

namespace rm::game_ui {

namespace {

std::vector<const UiPlaceInfo*> Placers(const RuntimeRegistry* registry) {
    std::vector<const UiPlaceInfo*> out;
    if (!registry) return out;
    for (const auto& c : registry->Contributions<UiPlaceInfo>(kUiPlacePoint)) {
        if (c.item && c.item->owns) out.push_back(c.item);
    }
    return out;
}

std::function<bool(const game_production::SceneEntity&)> OwnsOf(const RuntimeRegistry* registry) {
    std::vector<const UiPlaceInfo*> placers = Placers(registry);
    if (placers.empty()) return nullptr;
    return [placers = std::move(placers)](const game_production::SceneEntity& canvas) {
        for (const UiPlaceInfo* p : placers) {
            if (p->owns(canvas)) return true;
        }
        return false;
    };
}

}  // namespace

bool PlacedElsewhere(const RuntimeRegistry* registry, const game_production::SceneEntity& canvas) {
    for (const UiPlaceInfo* p : Placers(registry)) {
        if (p->owns(canvas)) return true;
    }
    return false;
}

UiElsewhere ElsewhereOf(const RuntimeRegistry* registry) {
    UiElsewhere e;
    e.owns = OwnsOf(registry);
    return e;
}

UiElsewhere ScreenOnly(const RuntimeRegistry* registry) {
    UiElsewhere e;
    e.owns = OwnsOf(registry);
    e.place = [](const game_production::SceneEntity&, int) { return std::optional<Affine>(); };
    return e;
}

UiElsewhere CardsOf(const RuntimeRegistry* registry, Vec2 screen) {
    UiElsewhere e;
    e.owns = OwnsOf(registry);
    e.place = [screen](const game_production::SceneEntity& canvas, int) -> std::optional<Affine> {
        Vec2 size{1, 1};
        if (const game_production::Component* c = canvas.FindComponent(reflect::TypeOf<UiCanvas>().name); c && c->Known()) {
            const auto* cv = static_cast<const UiCanvas*>(c->value.Get());
            size = {std::max(cv->reference.x, 1.f), std::max(cv->reference.y, 1.f)};
        }
        const float k = std::min(CanvasScale(UiScaleMode::Fit, size, {screen.x * 0.9f, screen.y * 0.9f}), 4.f);
        return Translate({(screen.x - size.x * k) * 0.5f, (screen.y - size.y * k) * 0.5f}) * Scaling(k, k);
    };
    return e;
}

std::vector<UiPlaceHit> PlaceHits(const RuntimeRegistry* registry, const UiPlaceFrame& f) {
    std::vector<UiPlaceHit> out;
    for (const UiPlaceInfo* p : Placers(registry)) {
        if (p->hits) p->hits(f, out);
    }
    std::stable_sort(out.begin(), out.end(), [](const UiPlaceHit& a, const UiPlaceHit& b) { return a.distance < b.distance; });
    return out;
}

Vec2 PointerInTree(const UiTree& tree, Vec2 screenPointer, std::span<const UiPlaceHit> hits, int held) {
    auto onBoard = [&](const UiPlaceHit& h) -> std::optional<Vec2> {
        const UiNode* root = tree.Find(h.canvas);
        if (!root || root->parent >= 0 || root->area == 0) return std::nullopt;
        // (板はキャンバスの箱そのもの: キャンバスの出る・消える動きは板の絵の中の動き)
        const Vec2 o = PlacedOrigin(root->area);
        return Vec2{o.x + h.at.x, o.y + h.at.y};
    };
    if (held) {
        const UiNode* root = tree.Find(held);
        if (root && root->area != 0) {
            for (const UiPlaceHit& h : hits) {
                if (h.canvas != held) continue;
                if (const auto p = onBoard(h)) return *p;
            }
        }
    }
    if (TopAt(tree, screenPointer)) return screenPointer;  // (画面の UI はいつも 3D の世界の板より手前)
    for (const UiPlaceHit& h : hits) {
        if (!h.inside || h.hidden) continue;
        const auto p = onBoard(h);
        if (p && TopAt(tree, *p)) return *p;
    }
    return screenPointer;
}

}  // namespace rm::game_ui
