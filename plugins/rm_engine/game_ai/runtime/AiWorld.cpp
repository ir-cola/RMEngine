#include "rm_engine/game_ai/runtime/AiWorld.h"

#include "base/Log.h"
#include "platform/Shell.h"
#include "rm_engine/game_ai/runtime/AiPorts.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <unordered_set>
#include <utility>

namespace rm::game_ai {

namespace {

using game_production::Scene;
using game_production::SceneEntity;

constexpr char kWorldKey[] = "rm_engine.game_ai.world";

template <class T>
const T* Get(const SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Length(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Vec3 Normalize(Vec3 a) {
    const float l = Length(a);
    return l > 1e-6f ? Mul(a, 1.f / l) : Vec3{0, 0, 0};
}

// 2D の物: Transform 2D を持ち、3D の Transform を持たない。
bool IsFlat(const SceneEntity& e) { return Get<space2d::Transform2D>(e) && !Get<space3d::Transform>(e); }

// 親をたどったワールド行列 (Transform の無い物は飛ばす)。
space3d::Mat4 World3D(const Scene& scene, int entity) {
    std::vector<const space3d::Transform*> chain;
    for (const SceneEntity* e = scene.Find(entity); e; e = e->data.parent ? scene.Find(e->data.parent) : nullptr) {
        if (const auto* t = Get<space3d::Transform>(*e)) chain.push_back(t);
    }
    space3d::Mat4 m;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) m = m * space3d::LocalMatrix(**it);
    return m;
}
space2d::Mat3 World2D(const Scene& scene, int entity) {
    std::vector<const space2d::Transform2D*> chain;
    for (const SceneEntity* e = scene.Find(entity); e; e = e->data.parent ? scene.Find(e->data.parent) : nullptr) {
        if (const auto* t = Get<space2d::Transform2D>(*e)) chain.push_back(t);
    }
    space2d::Mat3 m;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) m = m * space2d::LocalMatrix(**it);
    return m;
}

// `e` が `root` か、その下の物か。
bool IsUnder(const Scene& scene, int e, int root) {
    for (int guard = 0; e != 0 && guard < 256; ++guard) {
        if (e == root) return true;
        const SceneEntity* en = scene.Find(e);
        e = en ? en->data.parent : 0;
    }
    return false;
}

bool HasTag(const AiSenses& s, const std::string& tag) {
    return !tag.empty() && std::find(s.tags.begin(), s.tags.end(), tag) != s.tags.end();
}

// 物 (タグの物) とその位置と見る点。
struct Tagged {
    int entity = 0;
    std::string tag;
    Vec3 position{0, 0, 0};
    bool flat = false;
};

// 目から `point` まで、隠す物が無いか (自分と、その下の物は通り抜け、相手と、その下の物に当たれば見えている)。
bool Clear(const Scene& scene, const physics::PhysicsWorld& physics, int self, int target, Vec3 eye, Vec3 point) {
    Vec3 from = eye;
    for (int i = 0; i < 4; ++i) {
        const Vec3 to = Sub(point, from);
        const float d = Length(to);
        if (d < 1e-4f) return true;
        const Vec3 dir = Mul(to, 1.f / d);
        const auto hit = physics.Raycast(from, dir, d, self);
        if (!hit) return true;
        if (IsUnder(scene, hit->entity, target)) return true;
        if (!IsUnder(scene, hit->entity, self)) return false;
        from = Add(hit->point, Mul(dir, 0.01f));  // (自分の持ち物: その先から撃ち直す)
    }
    return true;
}

// 3D の物を `dir` (ワールド) の向きへ回す (上のまわりだけ。1 秒に `degrees` 度まで)。
void TurnToward(Scene& scene, SceneEntity& e, Vec3 dir, float degrees) {
    game_production::Component* c = e.FindComponent(reflect::TypeOf<space3d::Transform>().name);
    if (!c || !c->Known() || dir.x * dir.x + dir.z * dir.z < 1e-6f) return;
    auto* t = static_cast<space3d::Transform*>(c->value.Get());
    const space3d::Mat4 parent = e.data.parent ? World3D(scene, e.data.parent) : space3d::Mat4{};
    space3d::WorldPlacement want = space3d::Decompose(space3d::WorldMatrix(parent, *t), t->rotation);
    const float to = std::atan2(dir.x, dir.z) * 180.f / std::numbers::pi_v<float>;  // (+Z が前)
    float d = std::fmod(to - want.rotation.y, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    if (std::abs(d) < 0.01f) return;
    want.rotation.y += std::clamp(d, -degrees, degrees);
    *t = space3d::FromWorld(*t, parent, want);
}

// アセットのバイト列 (書き出したゲーム: .rmpak / エディター: ファイル)。
std::optional<std::string> AssetBytes(const game_production::AssetAccess* assets, const AssetRef& ref, std::string* err) {
    std::optional<std::string> bytes;
    if (assets && assets->bytes) bytes = assets->bytes(ref);
    if (!bytes && assets && assets->file) {
        if (const auto file = assets->file(ref); !file.empty()) bytes = platform::ReadFileBytes(file, err);
    }
    if (!bytes && err && err->empty()) *err = "ファイルが見つかりません";
    return bytes;
}

}  // namespace

bool PositionOf(const Scene& scene, int entity, Vec3& out) {
    const SceneEntity* e = scene.Find(entity);
    if (!e) return false;
    if (IsFlat(*e)) {
        const space2d::Mat3 m = World2D(scene, entity);
        out = {m.tx, m.ty, 0};
        return true;
    }
    if (!Get<space3d::Transform>(*e)) return false;
    out = space3d::TransformPoint(World3D(scene, entity), {0, 0, 0});
    return true;
}

bool EyeOf(const Scene& scene, int entity, const AiSenses& s, const Vec3* facing, Eye& out) {
    const SceneEntity* e = scene.Find(entity);
    if (!e) return false;
    out = {};
    if (IsFlat(*e)) {
        const space2d::Mat3 m = World2D(scene, entity);
        out.flat = true;
        out.up = {0, 0, 1};
        out.position = {m.tx, m.ty, 0};
        const bool sideAgent = Get<game_x_navigation::NavSideAgent>(*e) != nullptr;
        Facing2D how = s.facing2D;
        if (how == Facing2D::Auto) how = sideAgent ? Facing2D::Sideways : Facing2D::Moved;
        out.side = how == Facing2D::Sideways;
        const Vec3 rotated = Normalize({m.a, m.b, 0});  // 右 (+X) の行き先
        Vec3 f = rotated;
        if (how != Facing2D::Rotation && facing && Length(*facing) > 1e-4f) f = Normalize(*facing);
        if (out.side) f = {f.x < 0 ? -1.f : 1.f, 0, 0};
        if (Length(f) < 0.5f) f = {1, 0, 0};
        out.forward = f;
        out.eye = out.side ? Vec3{m.tx, m.ty + s.eyeHeight, 0} : out.position;
        return true;
    }
    if (!Get<space3d::Transform>(*e)) return false;
    const space3d::Mat4 m = World3D(scene, entity);
    out.position = space3d::TransformPoint(m, {0, 0, 0});
    out.eye = Add(out.position, {0, s.eyeHeight, 0});
    out.forward = Normalize(Sub(space3d::TransformPoint(m, {0, 0, 1}), out.position));  // +Z が前 (ナビが回す向き)
    if (Length(out.forward) < 0.5f) out.forward = {0, 0, 1};
    return true;
}

void AiWorld::MakeNoise(Vec3 at, float loudness, int maker) { noises_.push_back({at, loudness, maker}); }

bool AiWorld::Alert(int from, int target, Vec3 at) {
    const Agent* a = Find(from);
    if (!a || a->team.empty()) return false;
    calls_.push_back({from, target, at});
    return true;
}

bool AiWorld::SetState(int entity, std::string_view name) {
    Agent* a = Find(entity);
    if (!a || !a->rules) return false;
    const int state = a->rules->FindState(name);
    if (state < 0) return false;
    a->forced = state;
    return true;
}

AiWorld::Agent* AiWorld::Find(int entity) {
    auto it = agents_.find(entity);
    return it == agents_.end() ? nullptr : &it->second;
}
const AiWorld::Agent* AiWorld::Find(int entity) const {
    auto it = agents_.find(entity);
    return it == agents_.end() ? nullptr : &it->second;
}

void AiWorld::Step(game_production::SystemContext& ctx) {
    Scene& scene = ctx.scene;
    const float dt = ctx.dt;
    // 気づくタグを持つかもしれない物 (動いている物の、タグのある物だけ)。
    std::vector<Tagged> tagged;
    std::unordered_set<int> alive;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        if (!t.activeInHierarchy) continue;
        alive.insert(t.entity->data.id);
        if (t.entity->data.tag.empty()) continue;
        Tagged g;
        g.entity = t.entity->data.id;
        g.tag = t.entity->data.tag;
        g.flat = IsFlat(*t.entity);
        if (PositionOf(scene, g.entity, g.position)) tagged.push_back(std::move(g));
    }
    // 物理の世界 (最初の刻みはまだ体が無いので、見ない: 壁を通して見えてしまう)。
    const physics::PhysicsWorld* physics = physics::FindWorldOf(scene);
    const bool canLook = steps_ > 0 || physics != nullptr;
    // 聞く音 (この刻みまでに出た物)。
    recent_ = std::move(noises_);
    noises_.clear();
    // 群れ: 前の刻みまでに出た知らせを届ける (受けた AI は、この刻みの黒板で「気づいた」)。
    if (!calls_.empty()) {
        std::vector<Mate> mates;
        for (const auto& [mid, m] : agents_) {
            if (!m.team.empty() && alive.contains(mid)) mates.push_back({mid, m.team, m.eye.position, m.eye.flat});
        }
        for (const Call& call : std::exchange(calls_, {})) {
            Agent* from = Find(call.from);
            if (!from) continue;
            const std::vector<int> to = AlertReceivers(mates, call.from, from->team, from->eye.position, from->alertRange, from->eye.flat);
            for (const int r : to) game_ai::Alert(agents_[r].board, call.target, call.at);
            if (!to.empty() && !from->toldCall) {
                from->toldCall = true;
                const SceneEntity* fe = scene.Find(call.from);
                log::Info("AI: 「{}」が仲間 {} 体に知らせました", fe ? fe->data.name : std::string(), to.size());
            }
        }
    }

    std::unordered_set<int> seenAgents;
    game_production::ForEachComponent(scene, reflect::TypeOf<AiSenses>().name, [&](SceneEntity& e, game_production::Component& c) {
        if (!c.Known()) return;
        const int id = e.data.id;
        if (!seenAgents.insert(id).second) return;  // (1 つの物に 2 つ: 最初の物だけ)
        const AiSenses& s = *static_cast<const AiSenses*>(c.value.Get());
        auto [it, fresh] = agents_.try_emplace(id);
        Agent& a = it->second;
        if (fresh) a.clock = FirstCheck(id, s.interval);
        a.team = s.team;
        a.alertRange = s.alertRange;
        // 2D の動いた向き (少しでも動いたら)。
        Vec3 here{0, 0, 0};
        if (PositionOf(scene, id, here)) {
            if (a.placed) {
                const Vec3 moved = Sub(here, a.lastPosition);
                if (Length(moved) > 1e-4f) a.facing = Normalize(moved);
            }
            a.lastPosition = here;
            a.placed = true;
        }
        if (!EyeOf(scene, id, s, &a.facing, a.eye)) return;
        const Eye& eye = a.eye;

        SenseInput in;
        // 今の相手の位置 (相手がまだいて動いている)。
        if (a.board.target != 0 && alive.contains(a.board.target)) {
            Vec3 p;
            if (PositionOf(scene, a.board.target, p)) in.targetNow = p;
        }
        // 見る番: 気づくタグの物を、距離 → 角度 → 光線の順に。
        if (canLook && CheckDue(a.clock, s.interval, dt)) {
            in.checked = true;
            std::vector<Candidate> visible;
            for (const Tagged& g : tagged) {
                if (g.entity == id || !HasTag(s, g.tag) || g.flat != eye.flat) continue;
                const Vec3 point = !eye.flat || eye.side ? Add(g.position, {0, s.lookHeight, 0}) : g.position;
                const bool keep = a.board.seen && a.board.target == g.entity;
                const float range = keep ? std::max(s.loseRange, s.sightRange) : s.sightRange;
                if (!InSight(eye.eye, eye.forward, point, range, s.sightAngle)) continue;
                if (s.occlusion && physics && !Clear(scene, *physics, id, g.entity, eye.eye, point)) continue;
                visible.push_back({g.entity, g.position, Length(Sub(point, eye.eye))});
            }
            in.seen = ChooseTarget(visible, a.board.target);
            for (const Candidate& v : visible) {
                if (v.entity == in.seen) in.seenAt = v.at;
            }
        }
        // 聞く: 届いた音の一番大きい物 (自分の音は聞かない)。
        float loudest = -1;
        for (const Noise& n : recent_) {
            if (n.maker == id || !Hears(eye.position, n.at, s.hearingRange, n.loudness) || n.loudness <= loudest) continue;
            loudest = n.loudness;
            in.heard = true;
            in.heardAt = n.at;
            const SceneEntity* maker = n.maker != 0 ? scene.Find(n.maker) : nullptr;
            in.heardMaker = maker && HasTag(s, maker->data.tag) ? n.maker : 0;
        }
        const int before = a.board.target;
        const BoardChange change = StepBoard(a.board, in, SenseParams{s.memory}, dt);
        if (change.noticed) {
            const char* how = a.board.seen ? "sight" : a.board.heard ? "hearing" : "alert";
            if (ctx.events) ctx.events->push_back({id, kNoticedEvent, 0, how, a.board.target});
            if (!a.everNoticed) {
                a.everNoticed = true;
                const SceneEntity* t = a.board.target ? scene.Find(a.board.target) : nullptr;
                log::Info("AI: 「{}」が{}に気づきました ({})", e.data.name, t ? "「" + t->data.name + "」" : std::string("音"),
                          a.board.seen ? "見た" : a.board.heard ? "聞いた" : "知らされた");
            }
        }
        if (change.lost && ctx.events) ctx.events->push_back({id, kLostEvent, 0, "", before});
        // 群れ: 相手を自分で見つけた (見た・相手の音を聞いた) ときだけ知らせる (知らされて気づいた AI は知らせ直さない: 広がり続けない)。
        if (change.noticed && (a.board.seen || in.heardMaker != 0)) {
            if (s.call == AiCall::Tell || s.call == AiCall::Both) calls_.push_back({id, a.board.target, a.board.known});
            if (s.call == AiCall::Shout || s.call == AiCall::Both) noises_.push_back({eye.position, 1.f, id});
        }
    });
    // 部品「AI」: ルールで状態を決め、動く (目と耳の無い物も黒板を持つ: 時間・自分の値)。
    std::unordered_set<int> brains;
    game_production::ForEachComponent(scene, reflect::TypeOf<AiBrain>().name, [&](SceneEntity& e, game_production::Component& c) {
        if (!c.Known()) return;
        const int id = e.data.id;
        if (!brains.insert(id).second) return;  // (1 つの物に 2 つ: 最初の物だけ)
        auto [it, fresh] = agents_.try_emplace(id);
        Agent& a = it->second;
        if (seenAgents.insert(id).second) {
            // (目と耳が無い: 見ないし聞かない。時間と忘れることだけ進める)
            StepBoard(a.board, SenseInput{}, SenseParams{}, dt);
            Vec3 here;
            if (PositionOf(scene, id, here)) a.eye.position = a.eye.eye = here;
            a.eye.flat = IsFlat(e);
        }
        Think(ctx, e, *static_cast<const AiBrain*>(c.value.Get()), a);
    });
    // 部品が無くなった物の黒板を捨てる。
    std::erase_if(agents_, [&](const auto& kv) { return !seenAgents.contains(kv.first); });
    ++steps_;
}

void AiWorld::Think(game_production::SystemContext& ctx, SceneEntity& e, const AiBrain& brain, Agent& a) {
    const int id = e.data.id;
    // ルールを読む (部品のルールが変わったときだけ)。行の問題は 1 度だけ知らせる。
    if (brain.rules.guid != a.rulesId) {
        a.rulesId = brain.rules.guid;
        a.rulesFailed = false;
        a.rules.reset();
        a.board.state = -1;
        a.rule = -1;
        a.checks.clear();
        a.motion.state = -1;
    }
    if (!a.rules && !a.rulesFailed && !brain.rules.Empty()) {
        std::string err;
        const auto bytes = AssetBytes(ctx.assets, brain.rules, &err);
        auto r = bytes ? ReadAiRules(*bytes, &err) : std::nullopt;
        if (!r) {
            a.rulesFailed = true;
            log::Warn("AI ({}): ルール (.rmai) を読めません ({})", e.data.name, err);
        } else {
            auto compiled = std::make_shared<const CompiledAiRules>(CompileAiRules(*r));
            for (size_t i = 0; i < compiled->rules.size(); ++i) {
                if (!compiled->rules[i].problem.empty()) log::Warn("AI ({}): ルール {}: {}", e.data.name, i + 1, compiled->rules[i].problem);
            }
            if (compiled->states.empty()) log::Warn("AI ({}): ルール (.rmai) に状態がありません", e.data.name);
            SeedValues(a.board, *compiled);
            a.rules = std::move(compiled);
        }
    }
    if (!a.rules || a.rules->states.empty()) return;
    const CompiledAiRules& rules = *a.rules;
    // 移る: 始め (最初の状態) / スクリプトの SetState / ルール。1 刻みに移るのは 1 回まで。
    auto enter = [&](int state) {
        const bool first = a.board.state < 0;
        EnterState(a.board, state);
        const std::string& name = rules.states[static_cast<size_t>(state)].name;
        if (ctx.events) ctx.events->push_back({id, kStateEvent, static_cast<double>(state), name, a.board.target});
        if (!first && !a.toldState) {
            // (書き出したゲームの検査 tools/check_export.ps1 がこの行を探す)
            log::Info("AI: 「{}」が状態「{}」になりました", e.data.name, name);
            a.toldState = true;
        }
    };
    int next = -1;
    if (a.board.state < 0 || static_cast<size_t>(a.board.state) >= rules.states.size()) {
        next = std::max(rules.initial, 0);
    } else if (a.forced >= 0 && static_cast<size_t>(a.forced) < rules.states.size()) {
        next = a.forced;
    }
    a.forced = -1;
    if (next >= 0) {
        a.rule = -1;
        a.checks.assign(rules.rules.size(), AiRuleCheck::Below);
        enter(next);
    } else if (const int to = StepAiRules(rules, a.board, a.eye.position, &a.rule, &a.checks); to >= 0) {
        enter(to);
    }
    // 状態の動き (ナビの行き先と速さ)。
    const AiState& state = rules.states[static_cast<size_t>(a.board.state)];
    const bool attacked = Act(ctx.scene, ctx.registry, e, a.eye.position, brain, state, a.board, a.motion, ctx.dt);
    if (state.action == AiAction::Attack && a.board.arrived) {
        // 届いている: 相手を向く (3D: 回す。ナビは止まっている間は向きを書かない / 2D: 前の向き)。
        const Vec3 to{a.board.known.x - a.eye.position.x, a.board.known.y - a.eye.position.y, a.board.known.z - a.eye.position.z};
        if (a.eye.flat) {
            if (to.x * to.x + to.y * to.y > 1e-6f) a.facing = Normalize({to.x, to.y, 0});
        } else {
            TurnToward(ctx.scene, e, to, 540.f * ctx.dt);
        }
    }
    if (attacked) {
        if (ctx.events) ctx.events->push_back({id, kAttackEvent, static_cast<double>(a.motion.attacks), state.name, a.board.target});
        if (!state.attackTrigger.empty() && ctx.registry) {
            for (const auto& s : ctx.registry->Contributions<AttackSignalInfo>(kAttackSignalPoint)) {
                if (s.item->send) s.item->send(ctx.scene, id, state.attackTrigger);
            }
        }
        if (!a.toldAttack) {
            a.toldAttack = true;
            const SceneEntity* t = a.board.target ? ctx.scene.Find(a.board.target) : nullptr;
            log::Info("AI: 「{}」が{}に攻撃の合図を送りました", e.data.name, t ? "「" + t->data.name + "」" : std::string("相手"));
        }
    }
}

AiWorld& AiWorldOf(Scene& scene) { return scene.PlayState<AiWorld>(kWorldKey); }
AiWorld* FindAiWorld(Scene& scene) { return scene.FindPlayState<AiWorld>(kWorldKey); }
const AiWorld* FindAiWorld(const Scene& scene) { return scene.FindPlayState<AiWorld>(kWorldKey); }

void RunAi(game_production::SystemContext& ctx) { AiWorldOf(ctx.scene).Step(ctx); }

}  // namespace rm::game_ai
