#include "rm_engine/game_production/runtime/ScreenViews.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace rm::game_production {

namespace {

// 正規化した枠 (左上 0・幅と高さ 1) の表。3 つ: 4 つの右下を空ける。
struct Unit {
    float x, y, w, h;
};
constexpr Unit kOne[] = {{0, 0, 1, 1}};
constexpr Unit kTopBottom[] = {{0, 0, 1, 0.5f}, {0, 0.5f, 1, 0.5f}};
constexpr Unit kLeftRight[] = {{0, 0, 0.5f, 1}, {0.5f, 0, 0.5f, 1}};
constexpr Unit kFour[] = {{0, 0, 0.5f, 0.5f}, {0.5f, 0, 0.5f, 0.5f}, {0, 0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f, 0.5f}};

std::span<const Unit> UnitsOf(SplitLayout layout) {
    switch (layout) {
    case SplitLayout::TopBottom: return kTopBottom;
    case SplitLayout::LeftRight: return kLeftRight;
    case SplitLayout::Three: return std::span(kFour).first(3);
    case SplitLayout::Four: return kFour;
    case SplitLayout::One: break;
    }
    return kOne;
}

float Clamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; }

}  // namespace

int PlayerCount(SplitLayout layout) { return static_cast<int>(UnitsOf(layout).size()); }

std::vector<ViewArea> SplitAreas(SplitLayout layout, Vec2 screen, bool divider) {
    std::vector<ViewArea> out;
    const std::span<const Unit> units = UnitsOf(layout);
    const bool split = units.size() > 1;
    for (const Unit& u : units) {
        // 両端を同じ式で丸める: となりの枠の始まりと、この枠の終わりが同じ数になる。
        float x0 = std::round(u.x * screen.x), y0 = std::round(u.y * screen.y);
        float x1 = std::round((u.x + u.w) * screen.x), y1 = std::round((u.y + u.h) * screen.y);
        if (split && divider) {
            // 内側の辺だけ、半分ずつ (合わせて 1 DIP) 削る。
            if (u.x > 0) x0 += 0.5f;
            if (u.y > 0) y0 += 0.5f;
            if (u.x + u.w < 1) x1 -= 0.5f;
            if (u.y + u.h < 1) y1 -= 0.5f;
        }
        out.push_back({x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)});
    }
    return out;
}

std::vector<ViewArea> PlayerAreas(const SplitScreen* split, Vec2 screen) {
    if (!split) return SplitAreas(SplitLayout::One, screen, false);
    return SplitAreas(split->layout, screen, split->divider);
}

ViewArea InsetArea(const CameraOutput& output, const ViewArea& parent) {
    const float x0 = Clamp01(output.position.x), y0 = Clamp01(output.position.y);
    const float x1 = Clamp01(output.position.x + std::max(0.f, output.size.x)), y1 = Clamp01(output.position.y + std::max(0.f, output.size.y));
    return {parent.x + x0 * parent.w, parent.y + y0 * parent.h, (x1 - x0) * parent.w, (y1 - y0) * parent.h};
}

float WidenedFov(float fovYDegrees, float wideAspect, float aspect) {
    if (!(wideAspect > 0) || !(aspect > 0) || aspect >= wideAspect) return fovYDegrees;
    constexpr float kRad = std::numbers::pi_v<float> / 180.f;
    const float half = std::clamp(fovYDegrees, 1.f, 179.f) * 0.5f * kRad;
    const float widened = 2.f * std::atan(std::tan(half) * wideAspect / aspect) / kRad;
    return std::clamp(std::max(fovYDegrees, widened), fovYDegrees, std::max(fovYDegrees, 170.f));
}

float WidenedHeight(float halfHeight, float wideAspect, float aspect) {
    if (!(wideAspect > 0) || !(aspect > 0) || aspect >= wideAspect) return halfHeight;
    return halfHeight * wideAspect / aspect;
}

std::vector<ScreenView> PlanViews(const SplitScreen* split, uint64_t gameCamera, std::span<const CameraAt> cameras, Vec2 screen) {
    std::vector<ScreenView> out;
    // 映す絵: 画面より先に (それを読む UI・マテリアルが同じフレームの絵を出す)。
    for (const CameraAt& c : cameras) {
        if (c.output && !c.output->target.Empty()) out.push_back({.camera = c.entity, .target = c.output->target.guid});
    }
    // プレイヤーの画面。
    const std::vector<ViewArea> areas = PlayerAreas(split, screen);
    const bool splitting = areas.size() > 1;
    auto present = [&](uint64_t id) { return std::any_of(cameras.begin(), cameras.end(), [&](const CameraAt& c) { return c.entity == id; }); };
    const float wide = screen.y > 0 ? screen.x / screen.y : 0.f;
    for (size_t i = 0; i < areas.size(); ++i) {
        uint64_t cam = gameCamera;
        if (splitting) {
            const EntityRef chosen[] = {split->camera1, split->camera2, split->camera3, split->camera4};
            const uint64_t want = chosen[i].id;
            if (i == 0 && want == 0) {
                cam = gameCamera;  // (1P のカメラが空: ゲームのカメラ)
            } else {
                cam = want != 0 && present(want) ? want : 0;
            }
        }
        out.push_back({.camera = cam, .area = areas[i], .player = static_cast<int>(i), .wideAspect = splitting && split->widen ? wide : 0.f});
    }
    // 重ねる枠: 重ねる順 (同じなら階層の順) に、上へ。映す絵にするカメラは重ねない。
    std::vector<const CameraAt*> insets;
    for (const CameraAt& c : cameras) {
        if (c.output && c.output->inset && c.output->target.Empty()) insets.push_back(&c);
    }
    std::stable_sort(insets.begin(), insets.end(), [](const CameraAt* a, const CameraAt* b) { return a->output->order < b->output->order; });
    const ViewArea whole{0, 0, screen.x, screen.y};
    for (const CameraAt* c : insets) {
        const int p = static_cast<int>(c->output->screen) - static_cast<int>(InsetScreen::Player1);
        if (p >= static_cast<int>(areas.size())) continue;  // (その画面が無い)
        const ViewArea parent = p >= 0 ? areas[static_cast<size_t>(p)] : whole;
        const ViewArea at = InsetArea(*c->output, parent);
        if (at.w < 1 || at.h < 1) continue;
        out.push_back({.camera = c->entity, .area = at, .inset = true});
    }
    return out;
}

std::vector<ScreenView> ScreenViews(const Scene& scene, const RuntimeRegistry& registry, uint64_t gameCamera, Vec2 screen) {
    std::unordered_map<std::string, const ComponentInfo*> cameraTypes;
    for (const auto& c : registry.Contributions<ComponentInfo>(kComponentPoint)) {
        if (c.item->camera) cameraTypes.emplace(c.item->type().name, c.item);
    }
    std::vector<CameraAt> cameras;
    for (const TreeEntry& t : scene.TreeOrder()) {
        if (!t.activeInHierarchy) continue;
        for (const Component& comp : t.entity->components) {
            const auto it = cameraTypes.find(comp.type);
            if (it == cameraTypes.end() || !comp.Known()) continue;
            cameras.push_back({static_cast<uint64_t>(t.entity->data.id), it->second->output ? it->second->output(comp.value.Get()) : nullptr});
            break;  // (1 つのエンティティは 1 回)
        }
    }
    return PlanViews(scene.Setting<SplitScreen>(), gameCamera, cameras, screen);
}

ViewArea Placed(const ViewArea& area, Vec2 screen, float x, float y, float w, float h) {
    const float kx = screen.x > 0 ? w / screen.x : 1.f, ky = screen.y > 0 ? h / screen.y : 1.f;
    return {x + area.x * kx, y + area.y * ky, area.w * kx, area.h * ky};
}

}  // namespace rm::game_production
