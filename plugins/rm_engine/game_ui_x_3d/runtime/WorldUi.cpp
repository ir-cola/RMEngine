#include "rm_engine/game_ui_x_3d/runtime/WorldUi.h"

#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace rm::game_ui_x_3d {

namespace {

using space3d::Cross;
using space3d::Dot;
using space3d::Length;
using space3d::Mat4;
using space3d::Normalize;
using space3d::TransformDirection;
using space3d::TransformPoint;
using space3d::operator+;
using space3d::operator-;
using space3d::operator*;

constexpr float kReferenceHeight = 1080.f;  // 「画面の上の大きさ」の 1 倍 = この高さの画面で 1 単位 1 ドット
constexpr float kFadeShare = 0.1f;          // 見える距離の終わりのこの割合で薄くなる

// 列ベクトルの射影の w (m[列][行])。
float ClipW(const Mat4& projection, Vec3 viewPoint) {
    return projection.m[0][3] * viewPoint.x + projection.m[1][3] * viewPoint.y + projection.m[2][3] * viewPoint.z + projection.m[3][3];
}

template <class T>
const T* PartOf(const game_production::SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

}  // namespace

std::optional<Board> PlaceBoard(const UiWorld& w, const Mat4& world, Vec2 canvas, const Mat4& view, const Mat4& projection) {
    const std::optional<Mat4> invView = space3d::Inverse(view);
    if (!invView || !(canvas.x > 0) || !(canvas.y > 0)) return std::nullopt;
    const Vec3 eye = TransformPoint(*invView, {0, 0, 0});
    const Vec3 camRight = Normalize(TransformDirection(*invView, {1, 0, 0}));
    const Vec3 camUp = Normalize(TransformDirection(*invView, {0, 1, 0}));
    Vec3 anchor = TransformPoint(world, {0, 0, 0});
    const float w0 = ClipW(projection, TransformPoint(view, anchor));
    if (!(w0 > 1e-4f)) return std::nullopt;  // カメラの後ろ
    Board b;
    b.distance = Length(anchor - eye);
    if (w.maxDistance > 0) {
        if (b.distance >= w.maxDistance) return std::nullopt;
        b.alpha = std::clamp((w.maxDistance - b.distance) / (w.maxDistance * kFadeShare), 0.f, 1.f);
    }
    // めり込み防止: カメラの方へ寄せる (カメラを越えない)。見える大きさは下で合わせる。
    if (w.push > 0 && b.distance > 1e-4f) anchor = anchor + Normalize(eye - anchor) * std::min(w.push, b.distance * 0.9f);
    const float w1 = std::max(ClipW(projection, TransformPoint(view, anchor)), 1e-4f);
    const float p11 = std::fabs(projection.m[1][1]);
    // 1 m が NDC でどれだけか (元の所と、寄せた所で)。
    const float ndcAt0 = p11 / w0, ndcAt1 = p11 / w1;
    const float base = 2.f * w.screenScale / kReferenceHeight;  // 画面の上の大きさの 1 単位の NDC
    float s = 0;                                                 // 1 単位の長さ (m)、寄せた所で
    switch (w.size) {
        case BoardSize::Screen: s = base / ndcAt1; break;
        case BoardSize::World: s = w.unit * ndcAt0 / ndcAt1; break;
        case BoardSize::Clamped: {
            const float lo = base * std::max(w.minScale, 0.f), hi = base * std::max(w.maxScale, w.minScale);
            s = std::clamp(w.unit * ndcAt0, lo, hi) / ndcAt1;
            break;
        }
    }
    if (!(s > 0) || !std::isfinite(s)) return std::nullopt;
    Vec3 right = camRight, up = camUp;
    switch (w.facing) {
        case BoardFacing::Camera: break;
        case BoardFacing::Upright: {
            up = {0, 1, 0};
            right = Normalize(Vec3{camRight.x, 0, camRight.z});
            if (Length(right) < 0.5f) right = {1, 0, 0};  // (真上・真下から見ている)
            break;
        }
        case BoardFacing::Fixed: {
            right = Normalize(TransformDirection(world, {1, 0, 0}));
            up = Normalize(TransformDirection(world, {0, 1, 0}));
            if (Length(right) < 0.5f) right = {1, 0, 0};
            if (Length(up) < 0.5f) up = {0, 1, 0};
            break;
        }
    }
    const float px = w.pivot.x * canvas.x, py = w.pivot.y * canvas.y;
    auto at = [&](float u, float v) { return anchor + right * ((u - px) * s) + up * ((py - v) * s); };
    b.corners = {at(0, 0), at(canvas.x, 0), at(canvas.x, canvas.y), at(0, canvas.y)};
    return b;
}

std::optional<BoardTouch> BoardPoint(const Board& board, Vec2 canvas, const space3d::Ray& ray) {
    const Vec3 o = board.corners[0];
    const Vec3 ex = board.corners[1] - o, ey = board.corners[3] - o;
    const Vec3 n = Cross(ex, ey);
    const float denom = Dot(ray.dir, n);
    if (std::fabs(denom) < 1e-12f) return std::nullopt;
    const float t = Dot(o - ray.origin, n) / denom;
    if (!(t > 0)) return std::nullopt;
    const Vec3 hit = ray.origin + ray.dir * t;
    const float xx = Dot(ex, ex), yy = Dot(ey, ey);
    if (!(xx > 0) || !(yy > 0)) return std::nullopt;
    BoardTouch touch;
    touch.at = {Dot(hit - o, ex) / xx * canvas.x, Dot(hit - o, ey) / yy * canvas.y};
    touch.distance = t;
    touch.inside = touch.at.x >= 0 && touch.at.y >= 0 && touch.at.x <= canvas.x && touch.at.y <= canvas.y;
    return touch;
}

const UiWorld* WorldOf(const game_production::SceneEntity& e) { return PartOf<UiWorld>(e); }

bool OwnsCanvas(const game_production::SceneEntity& canvas) { return PartOf<UiWorld>(canvas) && PartOf<game_ui::UiCanvas>(canvas); }

Vec2 CanvasSize(const game_production::SceneEntity& canvas) {
    const game_ui::UiCanvas* c = PartOf<game_ui::UiCanvas>(canvas);
    if (!c) return {1, 1};
    return {std::max(c->reference.x, 1.f), std::max(c->reference.y, 1.f)};
}

void BoardHits(const game_ui::UiPlaceFrame& f, std::vector<game_ui::UiPlaceHit>& out) {
    if (!f.camera || !(f.screen.x > 0) || !(f.screen.y > 0)) return;
    const int cameraId = static_cast<int>(f.camera);
    const game_production::SceneEntity* camEntity = f.scene.Find(cameraId);
    const game_x_3d::Camera* camera = camEntity ? PartOf<game_x_3d::Camera>(*camEntity) : nullptr;
    if (!camera) return;
    const Mat4 view = space3d::ViewFromWorld(game_x_3d::SeenFrom(*camera, game_x_3d::WorldMatrixOf(f.scene, cameraId)));  // (揺れも: 描いた絵と同じ)
    const Mat4 projection = game_x_3d::ProjectionOf(*camera, f.screen.x / f.screen.y);
    const std::optional<Mat4> inv = space3d::Inverse(projection * view);
    if (!inv) return;
    const Vec2 uv{f.pointer.x / f.screen.x, f.pointer.y / f.screen.y};
    const space3d::Ray ray = space3d::ScreenRay(*inv, uv.x * 2.f - 1.f, 1.f - uv.y * 2.f);
    // 隠れているか: 前に描いたゲームの絵のマウスの所の深度 (次の絵にも同じ所を頼む)。
    AskPointerDepth(uv);
    const std::optional<float> scene = SceneDistance(LastPointerDepth(), ray, uv);
    for (const game_production::SceneEntity& e : f.scene.Entities()) {
        const UiWorld* w = WorldOf(e);
        if (!w || !PartOf<game_ui::UiCanvas>(e)) continue;
        const Vec2 size = CanvasSize(e);
        const std::optional<Board> board = PlaceBoard(*w, game_x_3d::WorldMatrixOf(f.scene, e.data.id), size, view, projection);
        if (!board || !(board->alpha > 0.01f)) continue;
        const std::optional<BoardTouch> touch = BoardPoint(*board, size, ray);
        if (!touch) continue;
        game_ui::UiPlaceHit h;
        h.canvas = e.data.id;
        h.at = touch->at;
        h.distance = touch->distance;
        h.inside = touch->inside;
        h.hidden = w->depth != BoardDepth::OnTop && scene && touch->distance > *scene + 0.02f;
        out.push_back(h);
    }
}

// --- マウスの下の深度 ---------------------------------------------------------------------------

namespace {

std::mutex gDepthLock;
std::optional<Vec2> gAsked;
PointerDepth gDepth;

}  // namespace

void AskPointerDepth(Vec2 at) {
    std::lock_guard lock(gDepthLock);
    gAsked = at;
}

std::optional<Vec2> AskedPointerDepth() {
    std::lock_guard lock(gDepthLock);
    return gAsked;
}

void SetPointerDepth(const PointerDepth& d) {
    std::lock_guard lock(gDepthLock);
    gDepth = d;
}

PointerDepth LastPointerDepth() {
    std::lock_guard lock(gDepthLock);
    return gDepth;
}

std::optional<float> SceneDistance(const PointerDepth& d, const space3d::Ray& ray, Vec2 at) {
    if (!d.valid || !(d.depth < 0.999999f)) return std::nullopt;
    if (std::fabs(d.at.x - at.x) > 0.02f || std::fabs(d.at.y - at.y) > 0.02f) return std::nullopt;  // (マウスが動いた: 古い)
    // 読んだ点を世界に戻す (同時刻の絵のカメラで)。
    const float nx = d.at.x * 2.f - 1.f, ny = 1.f - d.at.y * 2.f;
    const Mat4& m = d.inverseViewProjection;
    const float x = m.m[0][0] * nx + m.m[1][0] * ny + m.m[2][0] * d.depth + m.m[3][0];
    const float y = m.m[0][1] * nx + m.m[1][1] * ny + m.m[2][1] * d.depth + m.m[3][1];
    const float z = m.m[0][2] * nx + m.m[1][2] * ny + m.m[2][2] * d.depth + m.m[3][2];
    const float w = m.m[0][3] * nx + m.m[1][3] * ny + m.m[2][3] * d.depth + m.m[3][3];
    if (std::fabs(w) < 1e-12f) return std::nullopt;
    const Vec3 p{x / w, y / w, z / w};
    return Dot(p - ray.origin, ray.dir);
}

}  // namespace rm::game_ui_x_3d
