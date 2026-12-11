#include "rm_engine/paths/editor/PathEdit.h"

#include "rm_engine/paths/runtime/PathWorld.h"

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
    const int id = IdOf(follower.path);
    return id > 0 && PathOn(scene, id) ? id : 0;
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

std::vector<PathLink> PathLinks(const game_production::Scene& scene, std::span<const int> shown) {
    std::vector<PathLink> out;
    auto isShown = [&](int id) { return std::find(shown.begin(), shown.end(), id) != shown.end(); };
    auto add = [&](PathLink l) {
        if (l.to == 0 || !PathOn(scene, l.to) || !(isShown(l.from) || isShown(l.to))) return;
        out.push_back(l);
    };
    for (const game_production::SceneEntity& e : scene.Entities()) {
        const int id = e.data.id;
        const Path* p = PathOn(scene, id);
        if (!p || p->shape == PathShape::Circle) continue;  // (円は点を持たない: 枝も合流も無い)
        for (size_t i = 0; i < p->points.size(); ++i) add({false, id, static_cast<int>(i), IdOf(p->points[i].branch), 0});
        if (p->shape == PathShape::Line && !p->points.empty()) {
            add({true, id, static_cast<int>(p->points.size()) - 1, IdOf(p->mergeTo), p->mergePoint});
        }
    }
    return out;
}

std::vector<int> LinkedPaths(std::span<const PathLink> links, std::span<const int> shown) {
    std::vector<int> out;
    auto add = [&](int id) {
        if (id == 0 || std::find(shown.begin(), shown.end(), id) != shown.end() || std::find(out.begin(), out.end(), id) != out.end()) return;
        out.push_back(id);
    };
    for (const PathLink& l : links) {
        add(l.from);
        add(l.to);
    }
    return out;
}

Vec3 StopPosition(const Path& path, const PathLine& line, int index) {
    if (line.circle) return PathPoseAt(line, 0).position;
    if (path.points.empty()) return {0, 0, 0};
    const int i = std::clamp(index, 0, static_cast<int>(path.points.size()) - 1);
    return path.points[static_cast<size_t>(i)].position;
}

std::vector<std::pair<Vec3, Vec3>> DashedLine(const Vec3& a, const Vec3& b, float dash) {
    std::vector<std::pair<Vec3, Vec3>> out;
    const Vec3 d = Sub(b, a);
    const float len = Length(d);
    if (!(dash > 0) || !(len > 1e-6f) || !std::isfinite(len)) return out;
    constexpr int kMost = 256;
    const float step = std::max(dash, len / (2.f * kMost));  // (遠くから見た長い線: 本数を抑える)
    for (float s = 0; s < len && static_cast<int>(out.size()) < kMost; s += 2 * step) {
        const float e = std::min(s + step, len);
        out.emplace_back(Add(a, Mul(d, s / len)), Add(a, Mul(d, e / len)));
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
    PathFollower f = follower;  // (進む向きだけ試し見のものに: TravelSign = moving)
    f.speed = 1;
    f.dir = moving < 0 ? -1 : 1;
    const FollowerPlacement placed = path::FollowerPoseAt(f, line, frame, flat2d, distance);
    return FollowerPose{placed.position, placed.face, placed.up};
}

}  // namespace rm::path
