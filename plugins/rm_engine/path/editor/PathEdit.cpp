#include "rm_engine/path/editor/PathEdit.h"

#include <algorithm>
#include <cmath>

namespace rm::path {

namespace {

template <class T>
const T* ComponentOf(const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = entity != 0 ? scene.Find(entity) : nullptr;
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

float Distance2(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

}  // namespace

const Path* PathOn(const game_production::Scene& scene, int entity) { return ComponentOf<Path>(scene, entity); }
const PathFollower* FollowerOn(const game_production::Scene& scene, int entity) { return ComponentOf<PathFollower>(scene, entity); }

int FollowedPath(const game_production::Scene& scene, const PathFollower& follower) {
    if (follower.path.Empty() || follower.path.id > 0x7fffffffu) return 0;
    const int id = static_cast<int>(follower.path.id);
    return PathOn(scene, id) ? id : 0;
}

std::vector<int> ShownPaths(const game_production::Scene& scene, std::span<const int> selection) {
    std::vector<int> out;
    auto add = [&](int id) {
        if (id != 0 && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    };
    for (const int id : selection) {
        if (PathOn(scene, id)) add(id);
        if (const PathFollower* f = FollowerOn(scene, id)) add(FollowedPath(scene, *f));
    }
    return out;
}

Vec3 FrameToWorld(const PathFrame& f, const Vec3& local) { return Add(f.origin, FrameDirection(f, local)); }

Vec3 FrameDirection(const PathFrame& f, const Vec3& d) { return Add(Add(Mul(f.x, d.x), Mul(f.y, d.y)), Mul(f.z, d.z)); }

std::optional<Vec3> FrameToLocal(const PathFrame& f, const Vec3& world) {
    // 3 本の軸の行列の逆 (クラメルの公式: 軸の外積と三重積)。
    const float det = Dot(f.x, Cross(f.y, f.z));
    if (!(std::abs(det) > 1e-12f) || !std::isfinite(det)) return std::nullopt;
    const Vec3 v = Sub(world, f.origin);
    const float inv = 1.f / det;
    return Vec3{Dot(v, Cross(f.y, f.z)) * inv, Dot(f.x, Cross(v, f.z)) * inv, Dot(f.x, Cross(f.y, v)) * inv};
}

int CurveSampleCount(const PathLine& line) {
    if (line.circle) return 64;
    return std::clamp(line.SegmentCount() * 16, 1, 4096);
}

std::vector<Vec3> CurvePoints(const PathLine& line, int count) {
    std::vector<Vec3> out;
    if (!line.Valid() || count < 1) return out;
    out.reserve(static_cast<size_t>(count) + 1);
    for (int i = 0; i <= count; ++i) {
        // (輪・円の最後は道のり = 長さ: WrapDistance で 0 に戻るので、最初の点と同じ所になる)
        const float d = line.length * static_cast<float>(i) / static_cast<float>(count);
        out.push_back(PathPoseAt(line, d).position);
    }
    return out;
}

int NearestScreenPoint(std::span<const std::optional<Vec2>> points, Vec2 mouse, float radius) {
    int best = -1;
    float bestD = radius;
    for (size_t i = 0; i < points.size(); ++i) {
        if (!points[i]) continue;
        const float d = Distance2(*points[i], mouse);
        if (d <= bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

std::optional<PolylineHit> NearestOnPolyline(std::span<const std::optional<Vec2>> points, Vec2 mouse, float radius) {
    std::optional<PolylineHit> best;
    for (size_t i = 0; i + 1 < points.size(); ++i) {
        if (!points[i] || !points[i + 1]) continue;
        const Vec2 a = *points[i], b = *points[i + 1];
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len2 = dx * dx + dy * dy;
        const float t = len2 > 1e-12f ? std::clamp(((mouse.x - a.x) * dx + (mouse.y - a.y) * dy) / len2, 0.f, 1.f) : 0.f;
        const float d = Distance2({a.x + dx * t, a.y + dy * t}, mouse);
        if (d <= radius && (!best || d < best->distance)) best = PolylineHit{static_cast<int>(i), t, d};
    }
    return best;
}

int InsertIndexAt(const PathLine& line, float distance) {
    const int segment = SegmentAt(line, distance);
    return segment < 0 ? -1 : segment + 1;
}

PathPoint InsertedPoint(const Path& path, int index, const Vec3& local) {
    PathPoint p;
    p.position = local;
    const int n = static_cast<int>(path.points.size());
    if (index >= 1 && index - 1 < n) p.speed = path.points[static_cast<size_t>(index - 1)].speed;
    return p;
}

void StepPreview(const PathLine& line, const Path& path, const PathFollower& follower, float dt, PreviewRun& run) {
    if (!run.playing) return;
    if (!line.Valid() || !std::isfinite(follower.speed) || follower.speed == 0.f) {
        run.playing = false;
        return;
    }
    float multiplier = 1.f;
    const int segment = SegmentAt(line, run.distance);
    if (!line.circle && segment >= 0 && static_cast<size_t>(segment) < path.points.size()) {
        multiplier = std::max(path.points[static_cast<size_t>(segment)].speed, 0.01f);
    }
    float d = run.distance + follower.speed * static_cast<float>(run.dir) * multiplier * std::max(dt, 0.f);
    const float len = line.length;
    if (d >= 0 && d <= len) {
        run.distance = d;
        return;
    }
    switch (follower.end) {
        case PathEnd::Stop:
            run.distance = std::clamp(d, 0.f, len);
            run.playing = false;
            return;
        case PathEnd::Loop:
            d = std::fmod(d, len);
            if (d < 0) d += len;
            run.distance = d;
            return;
        case PathEnd::PingPong:
            // 端で跳ね返す (一度に道の長さより進むことは無い前提で、行き過ぎた分だけ戻す)。
            d = d > len ? 2 * len - d : -d;
            run.distance = std::clamp(d, 0.f, len);
            run.dir = -run.dir;
            return;
    }
}

FollowerPose FollowerPoseAt(const PathLine& line, const PathFrame& frame, const PathFollower& follower, float distance, int moving,
                            bool flat2d) {
    const PathPose pose = PathPoseAt(line, distance);
    FollowerPose out;
    out.position = FrameToWorld(frame, pose.position);
    // 位置のずれは道の物の向きで (大きさは掛けない)。
    const Vec3 axes[3] = {frame.x, frame.y, frame.z};
    const float offset[3] = {follower.offset.x, follower.offset.y, follower.offset.z};
    for (int i = 0; i < 3; ++i) {
        if (offset[i] == 0.f) continue;
        if (const auto axis = Normalized(axes[i])) out.position = Add(out.position, Mul(*axis, offset[i]));
    }
    std::optional<Vec3> tangent;
    if (pose.tangent) {
        tangent = Normalized(FrameDirection(frame, *pose.tangent));
        if (tangent && moving < 0) tangent = Mul(*tangent, -1.f);
    }
    out.face = FacingDirection(follower.facing, out.position, tangent, frame.origin, flat2d);
    return out;
}

}  // namespace rm::path
