#include "rm_engine/game_ai/editor/AiLines.h"

#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_ai/runtime/AiWorld.h"

#include <algorithm>
#include <string>

namespace rm::game_ai {

namespace {

namespace theme = editor::theme;
using game_production::DebugDraw;
using game_production::DebugSpace;

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Lerp(Vec3 a, Vec3 b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }

// 点線 (`dashes` 本の線と、その間のすき間)。
void Dashed(DebugDraw& out, DebugSpace space, Vec3 a, Vec3 b, Color color, int dashes) {
    dashes = std::max(dashes, 1);
    for (int i = 0; i < dashes; ++i) {
        const float t0 = static_cast<float>(i) / static_cast<float>(dashes);
        out.Add(space, Lerp(a, b, t0), Lerp(a, b, t0 + 0.5f / static_cast<float>(dashes)), color, 0);
    }
}

void Cross(DebugDraw& out, DebugSpace space, Vec3 at, Vec3 up, float size, Color color) {
    // 平面の × (3D: 床の上 (X と Z) / 2D: 平面の X と Y)。
    const bool flat = up.z > 0.5f;
    const Vec3 u = flat ? Vec3{size, size, 0} : Vec3{size, 0, size};
    const Vec3 v = flat ? Vec3{size, -size, 0} : Vec3{size, 0, -size};
    out.Add(space, {at.x - u.x, at.y - u.y, at.z - u.z}, Add(at, u), color, 0);
    out.Add(space, {at.x - v.x, at.y - v.y, at.z - v.z}, Add(at, v), color, 0);
}

}  // namespace

void AiSceneLines(const game_production::Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    const AiWorld* world = FindAiWorld(scene);  // Play 中だけある
    const bool playing = world != nullptr;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const game_production::Component* c = t.entity->FindComponent(reflect::TypeOf<AiSenses>().name);
        if (!c || !c->Known()) continue;
        const AiSenses& s = *static_cast<const AiSenses*>(c->value.Get());
        const int id = t.entity->data.id;
        const bool chosen = all || playing || std::find(selection.begin(), selection.end(), id) != selection.end();
        if (!s.lines || !chosen) continue;
        const AiWorld::Agent* agent = world ? world->Find(id) : nullptr;
        Eye eye;
        if (agent) {
            eye = agent->eye;
        } else if (!EyeOf(scene, id, s, nullptr, eye)) {
            continue;
        }
        const DebugSpace space = eye.flat ? DebugSpace::Space2D : DebugSpace::Space3D;
        const float dim = t.activeInHierarchy ? 1.f : 0.35f;
        // 視界の扇 (目から縁まで)。
        const Color sight = theme::SceneAiSight().Alpha(dim);
        const std::vector<Vec3> arc = SightArc(eye.eye, eye.forward, eye.up, s.sightRange, s.sightAngle, 24);
        if (s.sightAngle < 360.f && !arc.empty()) {
            out.Add(space, eye.eye, arc.front(), sight, 0);
            out.Add(space, eye.eye, arc.back(), sight, 0);
        }
        for (size_t i = 0; i + 1 < arc.size(); ++i) out.Add(space, arc[i], arc[i + 1], sight, 0);
        // 聞こえる距離 (足元の点線の円)。
        if (s.hearingRange > 0) {
            const std::vector<Vec3> ring = SightArc(eye.position, eye.forward, eye.up, s.hearingRange, 360.f, 48);
            const Color hear = theme::SceneAiHearing().Alpha(dim);
            for (size_t i = 0; i + 1 < ring.size(); i += 2) out.Add(space, ring[i], ring[i + 1], hear, 0);
        }
        if (!agent) continue;
        // Play 中: 相手への線と、今の様子。
        const Board& b = agent->board;
        if (b.seen) {
            out.Add(space, eye.eye, b.known, theme::SceneAiSeen(), 0);
        } else if (b.aware) {
            Dashed(out, space, eye.eye, b.known, theme::SceneAiLost(), 12);
            Cross(out, space, b.known, eye.up, eye.flat ? 0.3f : 0.4f, theme::SceneAiLost());
        }
        // 今の状態の名前 (部品「AI」のルール) と、見えている / 気づいている。
        std::string label;
        if (agent->rules && b.state >= 0 && static_cast<size_t>(b.state) < agent->rules->states.size()) label = agent->rules->states[static_cast<size_t>(b.state)].name;
        if (b.aware) label += (label.empty() ? "" : " ・ ") + (b.seen ? editor::TrU8("見えている") : editor::TrU8("気づいている"));
        if (!label.empty()) {
            const Vec3 above = eye.flat ? Vec3{eye.eye.x, eye.eye.y + 0.6f, 0} : Vec3{eye.eye.x, eye.eye.y + 0.5f, eye.eye.z};
            out.AddText(space, above, label, b.seen ? theme::SceneAiSeen() : b.aware ? theme::SceneAiSight() : theme::TextDim, DebugDraw::kDefaultTextSize, 0);
        }
    }
}

}  // namespace rm::game_ai
