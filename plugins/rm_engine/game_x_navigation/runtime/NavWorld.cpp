#include "rm_engine/game_x_navigation/runtime/NavWorld.h"

#include "base/Log.h"
#include "platform/Shell.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/navigation/runtime/AutoLinks.h"
#include "rm_engine/navigation/runtime/Bake.h"
#include "rm_engine/navigation/runtime/NavFile.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <format>
#include <cmath>
#include <numbers>
#include <unordered_set>

namespace rm::game_x_navigation {

namespace {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;

constexpr char kWorldKey[] = "rm_engine.game_x_navigation.world";
constexpr float kCheckSeconds = 0.25f;  // 形の変化と遠い区画を調べる間
constexpr float kMovedFar = 0.05f;  // これより Transform がずれていたら、ほかの誰かが動かした (置き直す)
constexpr float kTeleport = 3.f;    // ほかの誰かが動かす物: これより離れたら跳んだ (置き直す。近ければ通路を保って移す)

// 群れの枠の数: 動く者の上限と、よける相手 (障害物) の枠を別に同じ数 (障害物が動く者の枠を使わないように)。
int CrowdSlots(int maxAgents) { return maxAgents * 2; }

float Dist(Vec3 a, Vec3 b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}
bool Inside(const navigation::NavBounds& b, Vec3 p, float margin) {
    return p.x >= b.min.x - margin && p.x <= b.max.x + margin && p.y >= b.min.y - margin && p.y <= b.max.y + margin && p.z >= b.min.z - margin &&
           p.z <= b.max.z + margin;
}
int IdOf(std::string_view s) {
    int v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc{} ? v : 0;
}

space3d::Transform* TransformOf(SceneEntity& e) {
    Component* c = e.FindComponent(reflect::TypeOf<space3d::Transform>().name);
    return c && c->Known() ? static_cast<space3d::Transform*>(c->value.Get()) : nullptr;
}
space2d::Transform2D* Transform2DOf(SceneEntity& e) {
    Component* c = e.FindComponent(reflect::TypeOf<space2d::Transform2D>().name);
    return c && c->Known() ? static_cast<space2d::Transform2D*>(c->value.Get()) : nullptr;
}
space3d::Mat4 MatOf(const Worlds& worlds, int id) {
    const auto it = worlds.find(id);
    return it != worlds.end() ? it->second : space3d::Mat4{};
}
// ワールドの位置 (2D の物は平面の (x, y) がナビの (x, 0, y))。
Vec3 PositionOf(const Worlds& worlds, int id) {
    const space3d::Mat4 m = MatOf(worlds, id);
    return {m.m[3][0], m.m[3][1], m.m[3][2]};
}
// 2D の物をワールドの平面の `at` に (`turn`: その角度へ多くて回す度。< 0: 回さない)。並び順は変えない。
void WriteFlat(SceneEntity& e, Worlds& worlds, Vec2 at, Vec2 toward, float turn) {
    space2d::Transform2D* t = Transform2DOf(e);
    if (!t) return;
    const space2d::Mat3 parent = Unlift(MatOf(worlds, e.data.parent));
    space2d::WorldPlacement2D want = space2d::Decompose(Unlift(MatOf(worlds, e.data.id)), t->rotation);
    want.position = at;
    want.order = t->order;
    if (turn >= 0 && toward.x * toward.x + toward.y * toward.y > 0.0025f) {
        const float to = std::atan2(toward.y, toward.x) * 180.f / std::numbers::pi_v<float>;
        float d = std::fmod(to - want.rotation, 360.f);
        if (d > 180.f) d -= 360.f;
        if (d < -180.f) d += 360.f;
        want.rotation += std::clamp(d, -turn, turn);
    }
    *t = space2d::FromWorld(*t, parent, 0, want);
    worlds[e.data.id] = Lift(parent * space2d::LocalMatrix(*t));
}

std::optional<std::string> ReadBaked(const game_production::AssetAccess* assets, const AssetRef& ref, std::string* why) {
    if (!assets) return std::nullopt;
    if (assets->bytes) {
        if (auto b = assets->bytes(ref)) return b;
    }
    if (assets->file) {
        if (const auto f = assets->file(ref); !f.empty()) return platform::ReadFileBytes(f, why);
    }
    return std::nullopt;
}

}  // namespace

float TurnToward(float yaw, Vec3 toward, float maxDegrees) {
    if (toward.x * toward.x + toward.z * toward.z < 1e-8f || !std::isfinite(yaw)) return yaw;
    const float want = std::atan2(toward.x, toward.z) * 180.f / std::numbers::pi_v<float>;
    float d = std::fmod(want - yaw, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    const float step = std::max(0.f, maxDegrees);
    return yaw + std::clamp(d, -step, step);
}

// 群れ (DetourCrowd の Update) を裏のスレッドで進める。Start の後は Wait するまで群れに触らない。
class CrowdWorker {
public:
    CrowdWorker() : thread_([this](std::stop_token stop) { Run(stop); }) {}
    ~CrowdWorker() {
        Wait();
        thread_.request_stop();
        wake_.notify_all();
    }
    void Start(std::vector<navigation::NavCrowd*> crowds, float dt) {
        Wait();
        {
            std::lock_guard lock(mutex_);
            crowds_ = std::move(crowds);
            dt_ = dt;
            busy_ = true;
        }
        wake_.notify_all();
    }
    void Wait() {
        std::unique_lock lock(mutex_);
        done_.wait(lock, [this] { return !busy_; });
    }

private:
    void Run(std::stop_token stop) {
        std::unique_lock lock(mutex_);
        while (wake_.wait(lock, stop, [this] { return busy_; })) {
            const std::vector<navigation::NavCrowd*> crowds = crowds_;
            const float dt = dt_;
            lock.unlock();
            for (navigation::NavCrowd* c : crowds) c->Update(dt);
            lock.lock();
            busy_ = false;
            done_.notify_all();
        }
    }
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::condition_variable done_;
    std::vector<navigation::NavCrowd*> crowds_;
    float dt_ = 0;
    bool busy_ = false;
    std::jthread thread_;
};

// ゲームの中の焼き直し 1 つ: 集めた形 (主のスレッドで) を裏で焼く。
struct RebakeJob {
    int volume = 0;
    std::shared_ptr<const navigation::NavData> previous;
    std::shared_ptr<navigation::NavData> result = std::make_shared<navigation::NavData>();
    std::string error;
    int baked = 0;
    bool partial = false;  // 変わった所のまわりだけ (区画の四角)
    std::atomic<bool> done{false};
    bool ok = false;
    std::jthread thread;
};

NavWorld::NavWorld() = default;
NavWorld::~NavWorld() {
    Sync();
    for (const auto& j : rebakes_) j->thread.request_stop();
}

void NavWorld::Sync() const {
    if (worker_) worker_->Wait();
}

void NavWorld::Rebake(int volume) { forced_.push_back(volume); }
bool NavWorld::Rebaking() const { return !rebakes_.empty() || !forced_.empty(); }
void NavWorld::WaitForRebakes() {
    for (const auto& j : rebakes_) {
        if (j->thread.joinable()) j->thread.join();
    }
}

NavWorld& NavWorldOf(Scene& scene) { return scene.PlayState<NavWorld>(kWorldKey); }

NavWorld* FindNavWorld(Scene& scene) {
    const std::shared_ptr<void>& slot = scene.PlayStatesOf().Slot(kWorldKey);
    return slot ? static_cast<NavWorld*>(slot.get()) : nullptr;
}

void RunNavigation(game_production::SystemContext& ctx) { NavWorldOf(ctx.scene).Step(ctx); }

void NavWorld::Load(Scene& scene, const game_production::AssetAccess* assets) {
    loaded_ = true;
    meshes_.clear();
    const NavSettings* settings = scene.Setting<NavSettings>();
    const int maxAgents = settings ? std::clamp(settings->maxAgents, 1, 1000) : 128;
    maxAgents_ = maxAgents;
    const Worlds worlds = WorldsOf(scene);
    for (const NavVolume& v : Volumes(scene, worlds)) {
        if (!v.active) continue;
        std::string why;
        navigation::NavFileHead head;
        std::optional<navigation::NavData> data;
        if (!v.volume.baked.Empty()) {
            if (const auto bytes = ReadBaked(assets, v.volume.baked, &why)) {
                data = navigation::ReadNavFile(*bytes, &head, &why);
                if (!data) log::Warn("ナビ: ナビメッシュ「{}」を読めません: {}", v.name, why);
            } else {
                log::Warn("ナビ: ナビメッシュ「{}」の焼いた物がありません{}", v.name, why.empty() ? std::string() : ": " + why);
            }
        } else if (!v.volume.runtimeBake) {
            log::Warn("ナビ: ナビメッシュ「{}」はまだ焼いていません (「ナビ」タブの「焼く」)", v.name);
        }
        if (!data) {
            if (!v.volume.runtimeBake) continue;
            data.emplace();  // (焼いた物が無い: 空から始めて、ゲームの中で焼く)
            data->bounds = v.bounds;
            const NavAgentType* t = settings ? FindAgentType(*settings, v.volume.agentType) : nullptr;
            head.agentType = t ? t->id : 0;
            head.fingerprint.clear();
        }
        Mesh m;
        m.flat = v.flat;
        m.volume = v.entity;
        m.name = v.name;
        m.agentType = head.agentType;
        m.bounds = data->bounds;
        m.runtimeBake = v.volume.runtimeBake;
        m.streamRadius = std::max(0.f, std::isfinite(v.volume.streamRadius) ? v.volume.streamRadius : 0.f);
        m.print = head.fingerprint;
        m.mesh = std::make_unique<navigation::NavMesh>();
        if (!m.mesh->Load(*data, &why)) {
            log::Warn("ナビ: ナビメッシュ「{}」を読めません: {}", v.name, why);
            continue;
        }
        m.crowd = std::make_unique<navigation::NavCrowd>();
        if (!m.mesh->Empty() && !m.crowd->Init(*m.mesh, CrowdSlots(maxAgents), std::max(data->agent.radius, 0.05f))) m.crowd.reset();
        log::Info("ナビ: ナビメッシュ「{}」を読みました (区画 {}・多角形 {})", v.name, m.mesh->Tiles(), m.mesh->Polygons());
        m.data = std::make_shared<const navigation::NavData>(std::move(*data));
        meshes_.push_back(std::move(m));
    }
}

NavWorld::Mesh* NavWorld::MeshAt(Vec3 at, int agentType, bool flat) {
    Mesh* any = nullptr;
    Mesh* first = nullptr;
    for (Mesh& m : meshes_) {
        if (m.flat != flat) continue;
        if (!first) first = &m;
        if (agentType != 0 && m.agentType != agentType) continue;
        if (Inside(m.bounds, at, 1.f)) return &m;
        if (!any) any = &m;
    }
    return any ? any : first;
}

navigation::NavFilter NavWorld::Filter(const NavSettings& s) const {
    NavSettings copy = s;
    for (NavAreaKind& a : copy.areas) {
        if (const auto it = costs_.find(a.id); it != costs_.end()) a.cost = it->second;
    }
    return FilterOf(copy);
}

std::bitset<64> NavWorld::Blocked(const NavSettings& s) const {
    NavSettings copy = s;
    for (NavAreaKind& a : copy.areas) {
        if (const auto it = open_.find(a.id); it != open_.end()) a.blocked = !it->second;
    }
    return BlockedOf(copy);
}

void NavWorld::Apply(Scene& scene) {
    const NavSettings* s = scene.Setting<NavSettings>();
    if (!s) return;
    const navigation::NavFilter filter = Filter(*s);
    const std::bitset<64> blocked = Blocked(*s);
    for (Mesh& m : meshes_) {
        m.mesh->SetBlockedAreas(blocked);
        if (m.crowd) m.crowd->SetFilter(filter);
    }
}

void NavWorld::Place(Agent& a, int entity, Vec3 at, const navigation::AgentParams& params, const NavAgent& c, std::string_view name) {
    if (a.mesh >= 0 && a.index >= 0 && meshes_[static_cast<size_t>(a.mesh)].crowd) {
        meshes_[static_cast<size_t>(a.mesh)].crowd->Remove(a.index);
        --meshes_[static_cast<size_t>(a.mesh)].agents;
    }
    a.mesh = a.index = -1;
    Mesh* m = MeshAt(at, IdOf(c.agentType), a.flat);
    // 型の合うナビメッシュが無いと MeshAt は別の型の物を返す (体の半径が違うので壁に近づきすぎる)。黙って歩かせていたので
    // 1 度だけ知らせる (2026-12-04)。
    if (const int want = IdOf(c.agentType); m && want != 0 && m->agentType != 0 && m->agentType != want && !a.warnedType) {
        a.warnedType = true;
        log::Warn("ナビ: 「{}」の型で焼いたナビメッシュがありません。別の型のナビメッシュ「{}」を歩きます (壁に近づきすぎることがあります)", name, m->name);
    }
    if (m && m->crowd && m->agents - m->obstacles < maxAgents_) {  // (障害物の枠は数えない)
        a.index = m->crowd->Add(at, params);
        if (a.index >= 0) {
            a.mesh = static_cast<int>(m - meshes_.data());
            ++m->agents;
            a.written = at;
            a.pending = a.hasTarget && !a.stopped;  // (行き先はもう一度頼む)
            a.warnedOff = false;
            a.view = m->crowd->View(a.index);  // (前の場所の通路の先にあった線などを残さない)
            a.crossing.reset();
            return;
        }
    }
    const OffMeshNote note = OffMeshNoteOf(m != nullptr, m && m->mesh->Empty(), m && m->runtimeBake, m && m->crowd, m ? m->agents : 0);
    if (note != OffMeshNote::Wait && !a.warnedOff) {  // (焼き直しを待つ間は黙る: 焼けたら置き直して、外ならそこで知らせる)
        a.warnedOff = true;
        switch (note) {
            case OffMeshNote::NoMesh:
                log::Warn("ナビ: 「{}」が歩くナビメッシュがありません (焼いたナビメッシュの範囲の中に置いてください)", name);
                break;
            case OffMeshNote::NotBaked:
                log::Warn("ナビ: ナビメッシュ「{}」にはまだ歩ける面がありません (「{}」は歩きません)", m->name, name);
                break;
            case OffMeshNote::OffOrFull:
                log::Warn("ナビ: 「{}」はナビメッシュの外か、動く者の上限を超えています (ナビメッシュ「{}」)", name, m->name);
                break;
            default:
                log::Warn("ナビ: 「{}」はナビメッシュ「{}」の外にいます", name, m->name);
                break;
        }
    }
    (void)entity;
}

void NavWorld::Step(game_production::SystemContext& ctx) {
    Scene& scene = ctx.scene;
    Sync();  // (前の刻みの裏の群れの計算を待つ)
    if (!loaded_) Load(scene, ctx.assets);
    SwapRebaked();
    Apply(scene);
    const NavSettings* settings = scene.Setting<NavSettings>();
    Worlds worlds = WorldsOf(scene);
    ApplyDoorsAndLinks(scene, worlds);
    std::vector<const NavMoverInfo*> movers;
    if (ctx.registry) {
        for (const auto& m : ctx.registry->Contributions<NavMoverInfo>(kNavMoverPoint)) movers.push_back(m.item);
    }
    std::stable_sort(movers.begin(), movers.end(), [](const NavMoverInfo* x, const NavMoverInfo* y) { return x->order < y->order; });

    checkTimer_ += ctx.dt;
    const bool check = checkTimer_ >= kCheckSeconds || !forced_.empty();
    if (check) {
        checkTimer_ = 0;
        CheckRebakes(ctx, worlds);
        ReadSideGrounds(ctx, worlds);
    }
    if (stepped_) {  // (前の刻みで裏で進めた分を書く)
        stepped_ = false;
        WriteAgents(ctx, worlds);
    }
    if (check) Stream(scene, worlds);

    // 3: 動く者を群れに (今の位置・頼まれたこと・速さ)。
    std::unordered_set<int> seen;
    const std::string type = reflect::TypeOf<NavAgent>().name;
    game_production::ForEachComponent(scene, type, [&](SceneEntity& e, Component& comp) {
        const int id = e.data.id;
        if (seen.count(id)) return;  // (1 つの物に 1 つ)
        seen.insert(id);
        const NavAgent& c = *static_cast<const NavAgent*>(comp.value.Get());
        const Vec3 at = PositionOf(worlds, id);
        Agent& a = agents_[id];
        if (const bool flat = IsFlat(e); flat != a.flat) a.flat = flat, a.index = -1;
        // 動かす人は 1 人だけ: order の小さい持ち主 (いなければナビが Transform を)。「ルートモーションで歩く」の物は
        // アニメーションが動かす (止まっている間もナビは位置を書かない: 歩き始めで飛ばない)。
        static const NavMoverInfo kRootWalk{.order = -100, .turns = true};
        static const NavMoverInfo kRootWalkTurned{.order = -100, .turns = false};
        a.mover = nullptr;
        if (c.rootMotion) {
            a.mover = c.rootTurnByNav ? &kRootWalkTurned : &kRootWalk;
        } else {
            for (const NavMoverInfo* m : movers) {
                if (m->owns && m->owns(scene, id)) {
                    a.mover = m;
                    break;
                }
            }
        }
        if (a.mover && a.mover != a.noted && a.mover->note) log::Info("ナビ: {}", std::vformat(a.mover->note, std::make_format_args(e.data.name)));
        a.noted = a.mover;
        const NavAgentType* t = settings ? FindAgentType(*settings, c.agentType) : nullptr;
        navigation::AgentParams p;
        if (t) p.radius = t->radius, p.height = t->height;
        const float speed = a.speed >= 0 ? a.speed : c.speed;
        p.maxSpeed = std::max(0.f, std::isfinite(speed) ? speed : 0.f);
        p.maxAcceleration = std::max(0.f, std::isfinite(c.acceleration) ? c.acceleration : 0.f);
        p.avoid = c.avoid == NavAvoid::Careful ? 2 : c.avoid == NavAvoid::Normal ? 1 : 0;
        p.separation = 0.5f + 3.f * static_cast<float>(std::clamp(c.priority, 0, 99)) / 99.f;  // (大きいほど離れる = 道をゆずる)
        // 着く前にゆるめる: 止まれる距離 (v² / 2a) より近くなったら、残りに比べて速さを落とす。
        if (c.slowDown && a.hasTarget && !a.stopped && a.remaining > 0 && p.maxAcceleration > 0) {
            const float brake = std::max(p.maxSpeed * p.maxSpeed / (2.f * p.maxAcceleration), p.radius * 2.f);
            if (a.remaining < brake) p.maxSpeed *= std::max(0.15f, std::sqrt(a.remaining / brake));
        }
        if (a.index < 0 || (!a.mover && a.mesh >= 0 && Dist(at, a.written) > kMovedFar) || (a.mover && Dist(at, a.view.position) > kTeleport)) {
            Place(a, id, at, p, c, e.data.name);
        } else if (meshes_[static_cast<size_t>(a.mesh)].crowd) {
            navigation::NavCrowd& cr = *meshes_[static_cast<size_t>(a.mesh)].crowd;
            cr.SetParams(a.index, p);
            if (a.mover) cr.MoveTo(a.index, at);  // (物理やクリップが動かした所へ。通路は保つ)
        }
        if (a.index < 0) return;
        navigation::NavCrowd& crowd = *meshes_[static_cast<size_t>(a.mesh)].crowd;
        if (a.pending && !a.waitingLink) {
            a.pending = false;
            if (a.hasTarget && !a.stopped) {
                a.arrived = false;
                if (!crowd.SetTarget(a.index, a.target)) {
                    // 行けない行き先: 前の行き先へ歩き続けない (行き先なしで止まる - 2026-12-04)。知らせるのは 1 回
                    // (スクリプトが毎秒同じ行き先を頼んでも。行ける行き先が決まったら、また外れたときに 1 回 - 2026-12-09)。
                    if (!a.warnedTarget) log::Warn("ナビ: 「{}」の行き先の近くにナビメッシュがありません", e.data.name);
                    a.warnedTarget = true;
                    crowd.ClearTarget(a.index);
                    a.hasTarget = false;
                } else {
                    a.warnedTarget = false;
                }
            } else {
                crowd.ClearTarget(a.index);
            }
        }
        // 「スクリプトにまかせる」つなぎの線: Detour が渡り始める前 (始めの近く) で止まり、スクリプトにイベント NavLink。
        if (!a.waitingLink && a.hasTarget && !a.stopped && a.view.nextLink && a.view.toNextLink < p.radius * 2.25f + 0.4f) {
            const SceneEntity* le = (a.view.nextLink & navigation::kAutoLinkBit) ? nullptr : scene.Find(static_cast<int>(a.view.nextLink));
            const Component* lc = le ? le->FindComponent(reflect::TypeOf<NavLink>().name) : nullptr;
            if (lc && lc->Known() && static_cast<const NavLink*>(lc->value.Get())->move == NavLinkMove::Script) {
                a.waitingLink = a.view.nextLink;
                crowd.ClearTarget(a.index);
                if (ctx.events) ctx.events->push_back({id, kNavLinkEvent, static_cast<double>(a.waitingLink), le->data.name, static_cast<int>(a.waitingLink)});
            }
        }
    });
    // (部品が無くなった・切った物は群れから外す)
    for (auto it = agents_.begin(); it != agents_.end();) {
        if (seen.count(it->first)) {
            ++it;
            continue;
        }
        if (it->second.mesh >= 0 && it->second.index >= 0 && meshes_[static_cast<size_t>(it->second.mesh)].crowd) {
            meshes_[static_cast<size_t>(it->second.mesh)].crowd->Remove(it->second.index);
            --meshes_[static_cast<size_t>(it->second.mesh)].agents;
        }
        it = agents_.erase(it);
    }

    StepObstacles(scene, worlds, ctx.dt);
    ReadGrids(ctx, worlds);
    StepGridAgents(ctx, worlds);
    StepSideAgents(ctx, worlds);

    // 4: 群れを進める。別のスレッドなら、次の刻みの始めに書く (1 刻みおくれ)。
    std::vector<navigation::NavCrowd*> busy;
    int walking = 0;
    for (Mesh& m : meshes_) {
        if (m.crowd && m.agents > 0) busy.push_back(m.crowd.get()), walking += m.agents;
    }
    const int from = settings ? settings->crowdThreadFrom : 32;
    if (from > 0 && walking >= from) {
        if (!worker_) worker_ = std::make_unique<CrowdWorker>();
        stepped_ = true;
        worker_->Start(std::move(busy), ctx.dt);
    } else {
        for (navigation::NavCrowd* c : busy) c->Update(ctx.dt);
        WriteAgents(ctx, worlds);
    }
}

void NavWorld::WriteAgents(game_production::SystemContext& ctx, Worlds& worlds) {
    Scene& scene = ctx.scene;
    const std::string type = reflect::TypeOf<NavAgent>().name;
    // Transform に書く・着いた。
    for (auto& [id, a] : agents_) {
        if (a.index < 0) continue;
        navigation::NavCrowd& crowd = *meshes_[static_cast<size_t>(a.mesh)].crowd;
        const uint32_t ahead = a.view.nextLink;  // (前の刻みで通路の先にあった線: 今渡り始めた線)
        const Vec3 before = a.view.position;
        a.view = crowd.View(a.index);
        a.remaining = a.hasTarget ? crowd.Remaining(a.index) : 0;
        SceneEntity* e = scene.Find(id);
        if (!e) continue;
        const Component* comp = e->FindComponent(type);
        const NavAgent* c = comp && comp->Known() ? static_cast<const NavAgent*>(comp->value.Get()) : nullptr;
        // 跳ぶつなぎの線: Detour はまっすぐ動かすので、その間の高さ (放物線) を足す。2D は画面の上 (平面の +Y) へ。
        Vec3 shown = a.view.position;
        if (!a.view.onLink) {
            a.crossing.reset();
        } else {
            if (!a.crossing && ahead) {
                const SceneEntity* le = (ahead & navigation::kAutoLinkBit) ? nullptr : scene.Find(static_cast<int>(ahead));
                const Component* lc = le ? le->FindComponent(reflect::TypeOf<NavLink>().name) : nullptr;
                const NavLink* l = lc && lc->Known() ? static_cast<const NavLink*>(lc->value.Get()) : nullptr;
                // 自動の線は跳ぶ (飛び降りは小さく、すき間は高め)。
                const bool autoJump = (ahead & navigation::kAutoLinkBit) != 0;
                if (autoJump || (l && l->move == NavLinkMove::Jump)) {
                    LinkCrossing x;
                    x.link = ahead;
                    x.from = before;
                    for (const navigation::NavLinkInput& li : meshes_[static_cast<size_t>(a.mesh)].mesh->Links()) {
                        if (li.id == ahead) x.to = Dist(before, li.a) > Dist(before, li.b) ? li.a : li.b;
                    }
                    const float speed = c ? std::max(c->speed, 0.1f) : 3.5f;
                    const float flat = std::sqrt((x.to.x - x.from.x) * (x.to.x - x.from.x) + (x.to.z - x.from.z) * (x.to.z - x.from.z));
                    x.duration = std::max(0.05f, flat / speed * 0.5f);  // (DetourCrowd が線を渡る時間と同じ)
                    x.height = l ? std::max(0.f, l->jumpHeight) : (ahead & navigation::kAutoDropBit) ? 0.3f : 0.8f;
                    a.crossing = x;
                }
            }
            if (a.crossing) {
                a.crossing->seconds += ctx.dt;
                (a.flat ? shown.z : shown.y) += JumpLift(a.crossing->height, a.crossing->seconds / a.crossing->duration);
            }
        }
        if (a.flat) {
            const Vec3 v = c && c->rootMotion ? a.view.desired : a.view.velocity;
            if (a.mover && a.mover->move) a.mover->move(scene, id, {v.x, 0, v.z});
            if (a.view.onMesh && !(a.mover && a.mover->turns)) {
                const Vec2 at = a.mover ? FromNav(PositionOf(worlds, id)) : FromNav(shown);
                WriteFlat(*e, worlds, at, {v.x, v.z}, c && c->face2D && c->turnSpeed > 0 ? c->turnSpeed * ctx.dt : -1.f);
                if (!a.mover) a.written = ToNav(at);
            }
            a.yaw = 0;  // (2D の混ぜる向き: moveX = 右、moveY = 上)
        } else {
        // 向きを決める速さ: ルートモーションで歩くときは欲しい速さ (立ち止まっている間も、行きたい向きへ回る)。
        const Vec3 v = c && c->rootMotion ? a.view.desired : a.view.velocity;
        if (a.mover && a.mover->move) a.mover->move(scene, id, {v.x, 0, v.z});  // (キャラクター: その速さで歩く。ルートモーション: 何もしない)
        if (space3d::Transform* t = TransformOf(*e); t && a.view.onMesh && !(a.mover && a.mover->turns)) {
            const auto up = worlds.find(e->data.parent);
            const space3d::Mat4 parent = up != worlds.end() ? up->second : space3d::Mat4{};
            const auto self = worlds.find(id);
            space3d::WorldPlacement want = space3d::Decompose(self != worlds.end() ? self->second : space3d::Mat4{}, t->rotation);
            if (!a.mover) want.position = shown;  // (ほかの誰かが動かす物は、向きだけ)
            if (c && c->turnSpeed > 0 && v.x * v.x + v.z * v.z > 0.0025f) want.rotation.y = TurnToward(want.rotation.y, v, c->turnSpeed * ctx.dt);
            *t = space3d::FromWorld(*t, parent, want);
            if (!a.mover) a.written = shown;  // (跳ぶ高さも込みで書いた所: 次の刻みで、ずれていなければ自分が書いた物)
            worlds[id] = space3d::WorldMatrix(parent, *t);
        }
        if (const auto self = worlds.find(id); self != worlds.end()) {
            const space3d::Mat4& m = self->second;
            a.yaw = std::atan2(m.m[2][0], m.m[2][2]) * 180.f / std::numbers::pi_v<float>;  // (+Z 軸の向き)
        }
        }
        // 5: 着いた (残りが止まる距離より短い)。
        const float stop = c ? std::max(c->stoppingDistance, 0.01f) : 0.1f;
        if (a.hasTarget && !a.stopped && !a.arrived && a.view.target == navigation::AgentView::Target::Moving && a.remaining <= stop) {
            a.arrived = true;
            a.hasTarget = false;
            crowd.ClearTarget(a.index);
            if (ctx.events) ctx.events->push_back({id, kNavArrivedEvent, 0.0, std::string(), id});
        }
    }
}

void NavWorld::SwapRebaked() {
    for (auto it = rebakes_.begin(); it != rebakes_.end();) {
        RebakeJob& job = **it;
        if (!job.done.load()) {
            ++it;
            continue;
        }
        if (job.thread.joinable()) job.thread.join();
        for (size_t i = 0; i < meshes_.size(); ++i) {
            Mesh& m = meshes_[i];
            if (m.volume != job.volume) continue;
            std::string why = job.error;
            auto mesh = std::make_unique<navigation::NavMesh>();
            if (!job.ok || !mesh->Load(*job.result, &why)) {
                log::Warn("ナビ: ナビメッシュ「{}」をゲームの中で焼けませんでした: {}", m.name, why);
                break;
            }
            m.crowd.reset();  // (古い群れは古いメッシュを指す: 先に捨てる)
            m.mesh = std::move(mesh);
            m.data = job.result;
            m.bounds = job.result->bounds;
            m.agents = m.obstacles = 0;
            m.crowd = std::make_unique<navigation::NavCrowd>();
            const int maxAgents = maxAgents_;
            if (!m.mesh->Empty() && !m.crowd->Init(*m.mesh, CrowdSlots(maxAgents), std::max(job.result->agent.radius, 0.05f))) m.crowd.reset();
            // この上にいた者・障害物は置き直す (行き先は覚えている)。扉と線の印もかけ直す。
            for (auto& [id, a] : agents_) {
                if (a.mesh == static_cast<int>(i)) a.mesh = a.index = -1, a.warnedOff = false;
                a.pending = a.hasTarget && !a.stopped;
            }
            for (auto& [id, o] : obstacles_) {
                std::erase_if(o.holes, [i](const auto& h) { return h.first == static_cast<int>(i); });
                if (o.mesh == static_cast<int>(i)) o.mesh = o.index = -1;
            }
            doorsPrint_ = ~doorsPrint_;
            log::Info("ナビ: ナビメッシュ「{}」をゲームの中で{}焼き直しました (区画 {} / {})", m.name, job.partial ? "変わった所だけ" : "", job.baked,
                      static_cast<size_t>(job.result->tilesX) * static_cast<size_t>(job.result->tilesZ));
            break;
        }
        it = rebakes_.erase(it);
    }
}

void NavWorld::CheckRebakes(game_production::SystemContext& ctx, const Worlds& worlds) {
    const std::vector<int> forced = std::move(forced_);
    forced_.clear();
    const NavSettings* settings = ctx.scene.Setting<NavSettings>();
    if (!settings || !ctx.registry) return;
    std::vector<const NavSourceInfo*> sources, rest;
    for (const auto& s : ctx.registry->Contributions<NavSourceInfo>(kNavSourcePoint)) {
        sources.push_back(s.item);
        if (!s.item->changes) rest.push_back(s.item);
    }
    // 変わった所を知らせる口 (地形): 前に聞いてから変わった箱を、触れるナビメッシュに積む (「ゲームの中で焼き直す」が切って
    // あっても。docs/TERRAIN.md 12 章)。
    for (const NavSourceInfo* s : sources) {
        if (!s->changes) continue;
        std::vector<navigation::NavBounds> boxes;
        const bool all = s->changes(ctx.scene, ctx.assets, changeStates_[s], boxes);
        const bool flat = std::string_view(s->space) == "2d";
        for (Mesh& m : meshes_) {
            if (m.flat != flat) continue;
            m.dirtyAll = m.dirtyAll || all;
            for (const navigation::NavBounds& b : boxes) {
                if (b.max.x >= m.bounds.min.x && b.min.x <= m.bounds.max.x && b.max.z >= m.bounds.min.z && b.min.z <= m.bounds.max.z) m.dirty.push_back(b);
            }
        }
    }
    auto wanted = [&](const Mesh& m) {
        return std::find(forced.begin(), forced.end(), 0) != forced.end() || std::find(forced.begin(), forced.end(), m.volume) != forced.end();
    };
    bool any = false;
    for (const Mesh& m : meshes_) any = any || m.runtimeBake || wanted(m) || !m.dirty.empty() || m.dirtyAll;
    if (!any) return;
    const std::vector<NavVolume> volumes = Volumes(ctx.scene, worlds);
    for (Mesh& m : meshes_) {
        const bool force = wanted(m);
        if (!m.runtimeBake && !force && m.dirty.empty() && !m.dirtyAll) continue;
        if (std::any_of(rebakes_.begin(), rebakes_.end(), [&](const auto& j) { return j->volume == m.volume; })) {
            if (force) forced_.push_back(m.volume);  // (焼き終わってから。変わった箱も残す)
            continue;
        }
        const auto v = std::find_if(volumes.begin(), volumes.end(), [&](const NavVolume& x) { return x.entity == m.volume; });
        const NavAgentType* type = v != volumes.end() ? FindAgentType(*settings, v->volume.agentType) : nullptr;
        if (!type) {
            m.dirty.clear();
            m.dirtyAll = false;
            continue;
        }
        // 全部を焼き直すか: 頼まれた / 「ゲームの中で焼き直す」で形が変わった (初めは全部の指紋、その後は変わった所を知らせる口を
        // 除いた指紋と、その口が箱で言えない変化)。
        bool full = force;
        if (m.runtimeBake) {
            const std::string restPrint = navigation::FingerprintText(Fingerprint(ctx.scene, worlds, *v, *type, rest, ctx.assets));
            if (!m.checked) {
                const std::string print = navigation::FingerprintText(Fingerprint(ctx.scene, worlds, *v, *type, sources, ctx.assets));
                full = full || print != m.print;
                m.print = print;
            } else {
                full = full || restPrint != m.restPrint || m.dirtyAll;
            }
            m.checked = true;
            m.restPrint = restPrint;
        } else if (m.dirtyAll && !m.warnedPartial) {
            m.warnedPartial = true;
            log::Warn("ナビ: ナビメッシュ「{}」の地形の場所・大きさ・層が変わりました。変わった区画だけを焼き直すので、それは入りません "
                      "(全部を焼き直すには、部品「ナビメッシュ」の「ゲームの中で焼き直す」をオンに)", m.name);
        }
        m.dirtyAll = false;
        std::optional<navigation::TileRect> only;
        if (!full) {
            if (m.dirty.empty()) continue;
            // 変わった所だけ: 箱をまとめた四角の区画を、そのまわりだけ集めて焼く。
            navigation::NavBounds box = m.dirty.front();
            for (const navigation::NavBounds& b : m.dirty) {
                box.min = {std::min(box.min.x, b.min.x), std::min(box.min.y, b.min.y), std::min(box.min.z, b.min.z)};
                box.max = {std::max(box.max.x, b.max.x), std::max(box.max.y, b.max.y), std::max(box.max.z, b.max.z)};
            }
            m.dirty.clear();
            if (!m.data || m.data->prints.empty() || m.data->obstacles != v->volume.obstacles) {
                if (!m.warnedPartial) {
                    m.warnedPartial = true;
                    log::Warn("ナビ: ナビメッシュ「{}」は区画ごとの指紋が無いので、変わった所だけを焼き直せません (エディターで焼き直してください)", m.name);
                }
                continue;
            }
            const navigation::TileRect r = navigation::TilesTouching(*m.data, box);
            if (r.Empty()) continue;
            only = r;
        }
        m.dirty.clear();
        NavVolume part = *v;
        if (only) part.bounds = navigation::CollectBounds(*m.data, *only);  // (まわりだけを集める)
        auto input = std::make_shared<navigation::NavInput>();
        if (!CollectInput(ctx.scene, worlds, part, sources, ctx.assets, {}, *input)) continue;
        navigation::BakeOptions options = BakeOptionsOf(*v, *type);
        options.threads = 2;  // (ゲームを止めないように少しだけ)
        options.only = only;
        auto job = std::make_unique<RebakeJob>();
        job->volume = m.volume;
        job->previous = m.data;
        job->partial = only.has_value();
        RebakeJob* j = job.get();
        job->thread = std::jthread([j, input, options](std::stop_token stop) mutable {
            if (j->previous && !j->previous->prints.empty()) {
                options.previous = j->previous.get();
                options.bakedTiles = &j->baked;
            }
            j->ok = navigation::Bake(*input, options, stop, nullptr, *j->result, &j->error);
            if (j->ok && !options.previous) j->baked = j->result->tilesX * j->result->tilesZ;
            j->done = true;
        });
        rebakes_.push_back(std::move(job));
    }
}

void NavWorld::Stream(Scene& scene, const Worlds& worlds) {
    bool any = false;
    for (const Mesh& m : meshes_) any = any || m.streamRadius > 0;
    if (!any) return;
    for (Mesh& m : meshes_) {
        if (!(m.streamRadius > 0) || !m.data) continue;
        std::vector<navigation::NavMesh::Center> centers;
        for (const auto& [id, a] : agents_) {
            if (a.flat != m.flat) continue;
            centers.push_back({PositionOf(worlds, id), m.streamRadius});
            if (a.hasTarget) centers.push_back({a.target, m.streamRadius});
        }
        game_production::ForEachComponent(scene, reflect::TypeOf<NavCenter>().name, [&](SceneEntity& e, Component& c) {
            if (IsFlat(e) != m.flat) return;
            const float r = static_cast<const NavCenter*>(c.value.Get())->radius;
            centers.push_back({PositionOf(worlds, e.data.id), r > 0 ? r : m.streamRadius});
        });
        m.mesh->Stream(*m.data, centers, m.streamRadius);
    }
}

void NavWorld::ApplyDoorsAndLinks(Scene& scene, const Worlds& worlds) {
    // 閉じた扉 (部品「ナビのエリア」の「閉じている」) と、切ったつなぎの線 (「使える」を外した・部品を切った物)。
    std::vector<navigation::NavAreaVolume> closed, closedFlat;
    std::vector<uint32_t> off;
    navigation::Hasher h;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        if (const Component* c = e.FindComponent(reflect::TypeOf<NavArea>().name); c && c->Known() && t.activeInHierarchy) {
            const NavArea& a = *static_cast<const NavArea*>(c->value.Get());
            if (a.closed) {
                const bool flat = IsFlat(e);
                if (auto v = AreaVolumeOf(a, MatOf(worlds, e.data.id), flat)) {
                    h.Int(flat ? 1 : 0);
                    for (const Vec2& p : v->outline) h.Float(p.x), h.Float(p.y);
                    h.Float(v->minY), h.Float(v->maxY);
                    (flat ? closedFlat : closed).push_back(std::move(*v));
                }
            }
        }
        if (const Component* c = e.FindComponent(reflect::TypeOf<NavLink>().name); c && c->Known()) {
            if (!t.activeInHierarchy || !static_cast<const NavLink*>(c->value.Get())->enabled) {
                off.push_back(static_cast<uint32_t>(e.data.id));
                h.Int(e.data.id);
            }
        }
    }
    if (h.Value() == doorsPrint_) return;
    doorsPrint_ = h.Value();
    for (Mesh& m : meshes_) {
        m.mesh->SetClosedVolumes(m.flat ? closedFlat : closed);
        for (const navigation::NavLinkInput& l : m.mesh->Links()) m.mesh->SetLinkEnabled(l.id, std::find(off.begin(), off.end(), l.id) == off.end());
    }
}

void NavWorld::StepObstacles(Scene& scene, const Worlds& worlds, float dt) {
    std::unordered_set<int> seen;
    game_production::ForEachComponent(scene, reflect::TypeOf<NavObstacle>().name, [&](SceneEntity& e, Component& comp) {
        const int id = e.data.id;
        if (!seen.insert(id).second) return;
        const bool flat = IsFlat(e);
        const NavObstacle& c = *static_cast<const NavObstacle*>(comp.value.Get());
        const auto w = worlds.find(id);
        const space3d::Mat4 m = w != worlds.end() ? w->second : space3d::Mat4{};
        const Vec3 at{m.m[3][0], m.m[3][1], m.m[3][2]};
        auto len = [&](int col) { return std::sqrt(m.m[col][0] * m.m[col][0] + m.m[col][1] * m.m[col][1] + m.m[col][2] * m.m[col][2]); };
        // 2D: 大きさの X と Y が平面の幅と高さ (ナビの X と Z)。縦は床をまたぐ高さに。
        const Vec3 size = flat ? Vec3{std::fabs(c.size.x) * len(0), 2.f, std::fabs(c.size.y) * len(2)}
                               : Vec3{std::fabs(c.size.x) * len(0), std::fabs(c.size.y) * len(1), std::fabs(c.size.z) * len(2)};
        Obstacle& o = obstacles_[id];
        if (!o.seen || Dist(at, o.last) > 0.005f) {
            o.still = 0;
            o.seen = true;
            for (const auto& [mesh, hole] : o.holes) meshes_[static_cast<size_t>(mesh)].mesh->RemoveObstacle(hole);
            o.holes.clear();
        } else {
            o.still += dt;
        }
        o.last = at;
        // 止まった: ナビメッシュに穴をあける (動く障害物を使うナビメッシュだけ)。
        if (c.carve && o.holes.empty() && o.still >= std::max(0.f, c.stillTime)) {
            navigation::NavMesh::Obstacle ob;
            ob.box = c.shape == NavObstacleShape::Box;
            ob.center = ob.box ? at : Vec3{at.x, at.y - size.y * 0.5f, at.z};
            ob.radius = size.x * 0.5f;
            ob.height = size.y;
            ob.half = {size.x * 0.5f, size.y * 0.5f, size.z * 0.5f};
            ob.yawRadians = std::atan2(m.m[2][0], m.m[2][2]);
            for (size_t i = 0; i < meshes_.size(); ++i) {
                Mesh& mm = meshes_[i];
                if (mm.flat != flat || !mm.mesh->HasObstacles() || !Inside(mm.bounds, at, std::max(size.x, size.z))) continue;
                if (const uint32_t hole = mm.mesh->AddObstacle(ob)) o.holes.push_back({static_cast<int>(i), hole});
            }
        }
        // 穴が無い間 (動いている・穴をあけない): よける相手 (群れの中の、止まった者) を障害物の所に。
        if (o.holes.empty()) {
            if (o.index < 0) {
                if (Mesh* mm = MeshAt(at, 0, flat); mm && mm->flat == flat && mm->crowd && mm->obstacles < maxAgents_) {
                    navigation::AgentParams p;
                    p.radius = std::max(0.1f, std::max(size.x, size.z) * 0.5f);
                    p.height = std::max(0.1f, size.y);
                    p.maxSpeed = 0;
                    p.avoid = 0;
                    o.index = mm->crowd->Add(at, p);
                    if (o.index >= 0) o.mesh = static_cast<int>(mm - meshes_.data()), ++mm->agents, ++mm->obstacles;
                }
            } else if (meshes_[static_cast<size_t>(o.mesh)].crowd) {
                meshes_[static_cast<size_t>(o.mesh)].crowd->MoveTo(o.index, at);
            }
        } else if (o.index >= 0) {
            meshes_[static_cast<size_t>(o.mesh)].crowd->Remove(o.index);
            --meshes_[static_cast<size_t>(o.mesh)].agents;
            --meshes_[static_cast<size_t>(o.mesh)].obstacles;
            o.index = o.mesh = -1;
        }
    });
    for (auto it = obstacles_.begin(); it != obstacles_.end();) {
        if (seen.count(it->first)) {
            ++it;
            continue;
        }
        for (const auto& [mesh, hole] : it->second.holes) meshes_[static_cast<size_t>(mesh)].mesh->RemoveObstacle(hole);
        if (it->second.index >= 0 && meshes_[static_cast<size_t>(it->second.mesh)].crowd) {
            meshes_[static_cast<size_t>(it->second.mesh)].crowd->Remove(it->second.index);
            --meshes_[static_cast<size_t>(it->second.mesh)].agents;
            --meshes_[static_cast<size_t>(it->second.mesh)].obstacles;
        }
        it = obstacles_.erase(it);
    }
    // 頼んだ穴の区画を作り直す (1 刻みに多くて 4 区画: docs/NAVIGATION.md 5-6)。
    for (Mesh& m : meshes_) m.mesh->UpdateObstacles(dt, 4);
}

bool NavWorld::CompleteLink(Scene& scene, int entity) {
    const auto it = agents_.find(entity);
    if (it == agents_.end() || !it->second.waitingLink || it->second.mesh < 0) return false;
    Agent& a = it->second;
    Vec3 to = a.view.position;
    for (const navigation::NavLinkInput& l : meshes_[static_cast<size_t>(a.mesh)].mesh->Links()) {
        if (l.id == a.waitingLink) to = Dist(a.view.position, l.a) > Dist(a.view.position, l.b) ? l.a : l.b;
    }
    a.waitingLink = 0;
    const Vec3 target = a.target;
    const bool had = a.hasTarget;
    if (!Warp(scene, entity, to)) return false;
    if (had) SetDestination(entity, target);  // (行き先へ続ける)
    return true;
}

bool NavWorld::SetLinkEnabled(Scene& scene, int linkEntity, bool enabled) {
    SceneEntity* e = scene.Find(linkEntity);
    Component* c = e ? e->FindComponent(reflect::TypeOf<NavLink>().name) : nullptr;
    if (!c || !c->Known()) return false;
    static_cast<NavLink*>(c->value.Get())->enabled = enabled;
    return true;
}

bool NavWorld::SetAreaClosed(Scene& scene, int areaEntity, bool closed) {
    SceneEntity* e = scene.Find(areaEntity);
    Component* c = e ? e->FindComponent(reflect::TypeOf<NavArea>().name) : nullptr;
    if (!c || !c->Known()) return false;
    static_cast<NavArea*>(c->value.Get())->closed = closed;
    return true;
}

void NavWorld::SetDestination(int entity, Vec3 target) {
    if (const auto g = gridAgents_.find(entity); g != gridAgents_.end()) {
        GridAgent& ga = g->second;
        ga.target = FromNav(target);
        ga.hasTarget = ga.pending = true;
        ga.arrived = false;
        return;
    }
    Agent& a = agents_[entity];
    a.waitingLink = 0;
    a.hasTarget = true;
    a.target = target;
    a.arrived = false;
    a.pending = true;
}

void NavWorld::SetGridDestination(int entity, Vec2 target) {
    GridAgent& a = gridAgents_[entity];
    a.target = target;
    a.hasTarget = a.pending = true;
    a.arrived = false;
}

void NavWorld::SetSideDestination(int entity, Vec2 target) {
    SideAgent& a = sideAgents_[entity];
    a.target = target;
    a.hasTarget = a.pending = true;
    a.arrived = false;
    a.avoid.clear();
}

const NavWorld::SideAgent* NavWorld::FindSideAgent(int entity) const {
    const auto it = sideAgents_.find(entity);
    return it != sideAgents_.end() ? &it->second : nullptr;
}

void NavWorld::Stop(int entity) {
    if (const auto s = sideAgents_.find(entity); s != sideAgents_.end()) {
        s->second.stopped = true;
        return;
    }
    if (const auto g = gridAgents_.find(entity); g != gridAgents_.end()) {
        g->second.stopped = true;  // (向かっているマスまでは進む)
        return;
    }
    Agent& a = agents_[entity];
    a.stopped = true;
    a.pending = true;
}

void NavWorld::Resume(int entity) {
    if (const auto s = sideAgents_.find(entity); s != sideAgents_.end()) {
        s->second.stopped = false;
        s->second.pending = s->second.hasTarget;
        return;
    }
    if (const auto g = gridAgents_.find(entity); g != gridAgents_.end()) {
        g->second.stopped = false;
        g->second.pending = g->second.hasTarget;
        return;
    }
    Agent& a = agents_[entity];
    a.stopped = false;
    a.pending = true;
}

void NavWorld::SetSpeed(int entity, float speed) {
    const float v = std::isfinite(speed) ? std::max(0.f, speed) : -1.f;
    if (const auto s = sideAgents_.find(entity); s != sideAgents_.end()) s->second.speed = v;
    else if (const auto g = gridAgents_.find(entity); g != gridAgents_.end()) g->second.speed = v;
    else agents_[entity].speed = v;
}

bool NavWorld::Warp(Scene& scene, int entity, Vec3 position) {
    Sync();
    SceneEntity* e = scene.Find(entity);
    if (!e) return false;
    const bool flat = IsFlat(*e);
    Mesh* m = MeshAt(position, 0, flat);
    if (!m) return false;
    const auto p = m->mesh->ClosestPoint(position, {2, 4, 2});
    if (!p) return false;
    Worlds worlds = WorldsOf(scene);
    if (flat) {
        if (!Transform2DOf(*e)) return false;
        WriteFlat(*e, worlds, FromNav(*p), {}, -1);
    } else {
        space3d::Transform* t = TransformOf(*e);
        if (!t) return false;
        space3d::WorldPlacement want = space3d::Decompose(MatOf(worlds, entity), t->rotation);
        want.position = *p;
        *t = space3d::FromWorld(*t, MatOf(worlds, e->data.parent), want);
    }
    Agent& a = agents_[entity];
    a.flat = flat;
    a.hasTarget = false;
    a.arrived = false;
    a.pending = true;
    a.written = {1e30f, 1e30f, 1e30f};  // (次の刻みで置き直す)
    return true;
}

// --- マス目 ------------------------------------------------------------------------------------

Vec2 GridCellCenter(const NavGridData& g, navigation::GridCell c) {
    return space2d::TransformPoint(g.toWorld, {(static_cast<float>(c.x) + 0.5f) * g.cell.x, (static_cast<float>(c.y) + 0.5f) * g.cell.y});
}

navigation::GridCell GridCellOf(const NavGridData& g, Vec2 world) {
    const auto inv = space2d::Inverse(g.toWorld);
    const Vec2 p = inv ? space2d::TransformPoint(*inv, world) : world;
    return {static_cast<int>(std::floor(p.x / std::max(g.cell.x, 1e-4f))), static_cast<int>(std::floor(p.y / std::max(g.cell.y, 1e-4f)))};
}

const NavGridData* NavWorld::GridAt(Vec2 world) const {
    for (const NavGridData& g : grids_) {
        const navigation::GridCell c = GridCellOf(g, world);
        if (c.x >= g.x0 && c.y >= g.y0 && c.x < g.x0 + g.width && c.y < g.y0 + g.height) return &g;
    }
    return nullptr;
}

namespace {

navigation::GridQuery QueryOf(const NavGridData& g, int directions) {
    navigation::GridQuery q;
    q.cost = [&g](navigation::GridCell c) { return g.Cost(c.x, c.y); };
    q.directions = directions >= 16 ? navigation::GridDirections::Sixteen : directions >= 8 ? navigation::GridDirections::Eight
                                                                                          : navigation::GridDirections::Four;
    q.min = {g.x0, g.y0};
    q.max = {g.x0 + g.width - 1, g.y0 + g.height - 1};
    return q;
}

int DirectionsOf(NavGridDirections d) { return d == NavGridDirections::Sixteen ? 16 : d == NavGridDirections::Eight ? 8 : 4; }

float Len(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

}  // namespace

std::vector<Vec2> NavWorld::FindGridRoute(Vec2 from, Vec2 to, int directions) const {
    const NavGridData* g = GridAt(from);
    if (!g) return {};
    std::vector<Vec2> out;
    for (const navigation::GridCell c : navigation::FindGridPath(GridCellOf(*g, from), GridCellOf(*g, to), QueryOf(*g, directions))) {
        out.push_back(GridCellCenter(*g, c));
    }
    return out;
}

void NavWorld::ReadSideGrounds(game_production::SystemContext& ctx, const Worlds& worlds) {
    if (!ctx.registry) return;
    const NavSettings* settings = ctx.scene.Setting<NavSettings>();
    if (!settings) return;
    std::vector<const NavSourceInfo*> sources;
    for (const auto& s : ctx.registry->Contributions<NavSourceInfo>(kNavSourcePoint)) sources.push_back(s.item);
    const std::vector<SideVolume> volumes = SideVolumes(ctx.scene, worlds);
    std::vector<SideGround> next;
    bool changed = false;
    for (const SideVolume& v : volumes) {
        if (!v.active) continue;
        const auto old = std::find_if(grounds_.begin(), grounds_.end(), [&](const SideGround& g) { return g.volume == v.entity; });
        if (old != grounds_.end() && !old->runtime) {
            next.push_back(*old);
            continue;
        }
        const uint64_t print = SideFingerprint(ctx.scene, worlds, v, *settings, sources, ctx.assets);
        if (old != grounds_.end() && old->print == print) {
            next.push_back(*old);
            continue;
        }
        SideGround g;
        g.volume = v.entity;
        g.min = v.min, g.max = v.max;
        g.print = print;
        g.runtime = v.comp.runtimeBake;
        g.graph = std::make_shared<const navigation::SideGraph>(
            navigation::SideGraph::Build(SideInputOf(ctx.scene, worlds, v, sources, ctx.assets), v.min, v.max, SideParamsOf(v, *settings)));
        log::Info("ナビ: 横から見るナビ「{}」の足場を作りました (点 {})", v.name, g.graph->Nodes());
        next.push_back(std::move(g));
        changed = true;
    }
    grounds_ = std::move(next);
    groundsRead_ = true;
    if (changed) {
        for (auto& [id, a] : sideAgents_) a.placed = false;  // (置き直して道を探し直す)
    }
}

namespace {

// はしごの一歩の時間: 横に歩いてはしごへ・登る / 降りる・横に歩いて次の点へ。
struct ClimbTime {
    float in = 0, up = 0, out = 0, total = 0;
};
ClimbTime ClimbTimes(Vec2 from, const navigation::SideStep& s, float walk, float climb) {
    ClimbTime t;
    t.in = std::fabs(s.ladderX - from.x) / walk;
    t.up = std::fabs(s.to.y - from.y) / climb;
    t.out = std::fabs(s.to.x - s.ladderX) / walk;
    t.total = t.in + t.up + t.out;
    return t;
}
// 滑る一歩: 坂に沿って重力で速くなる (加速 = 重力 x 坂の sin)。始めの速さ v0 で長さ L を滑る時間。
float SlideAccel(Vec2 from, Vec2 to, float gravity) {
    const float length = std::hypot(to.x - from.x, to.y - from.y);
    return length > 1e-5f ? gravity * std::max(0.f, from.y - to.y) / length : 0.f;
}
float SlideTime(float length, float v0, float accel) {
    if (accel <= 1e-5f) return length / std::max(v0, 0.1f);
    return (-v0 + std::sqrt(v0 * v0 + 2.f * accel * length)) / accel;
}

Vec2 ClimbAt(Vec2 from, const navigation::SideStep& s, const ClimbTime& t, float time) {
    if (time < t.in) return {from.x + (s.ladderX - from.x) * (time / t.in), from.y};
    time -= t.in;
    if (time < t.up) return {s.ladderX, from.y + (s.to.y - from.y) * (time / t.up)};
    time -= t.up;
    if (time < t.out) return {s.ladderX + (s.to.x - s.ladderX) * (time / t.out), s.to.y};
    return s.to;
}

}  // namespace

void NavWorld::StepSideAgents(game_production::SystemContext& ctx, Worlds& worlds) {
    Scene& scene = ctx.scene;
    std::unordered_set<int> seen;
    const std::string type = reflect::TypeOf<NavSideAgent>().name;
    constexpr float kFallGravity = 20.f;
    // 動く床は今動いているか (道 × ナビが答える。答える者が無い: 動いている)。
    std::vector<const NavSourceInfo*> platformSources;
    if (ctx.registry) {
        for (const auto& s : ctx.registry->Contributions<NavSourceInfo>(kNavSourcePoint)) {
            if (s.item->platformMoving) platformSources.push_back(s.item);
        }
    }
    auto platformMoving = [&](int platform) {
        for (const NavSourceInfo* s : platformSources) {
            if (!s->platformMoving(scene, platform)) return false;
        }
        return true;
    };
    game_production::ForEachComponent(scene, type, [&](SceneEntity& e, Component& comp) {
        const int id = e.data.id;
        if (!seen.insert(id).second || !Transform2DOf(e)) return;
        const NavSideAgent& c = *static_cast<const NavSideAgent*>(comp.value.Get());
        SideAgent& a = sideAgents_[id];
        const Vec2 pos = FromNav(PositionOf(worlds, id));
        const Vec2 feet{pos.x, pos.y - c.footOffset};
        const SideGround* ground = nullptr;
        for (const SideGround& g : grounds_) {
            if (feet.x >= g.min.x - 0.5f && feet.x <= g.max.x + 0.5f && feet.y >= g.min.y - 0.5f && feet.y <= g.max.y + 0.5f) ground = &g;
        }
        if (!a.placed || std::hypot(pos.x - a.written.x, pos.y - a.written.y) > kMovedFar) {
            if (!ground || ground->graph->Nodes() == 0) {
                if (groundsRead_ && !a.warned) log::Warn("ナビ: 「{}」は横から見るナビの足場の外にいます", e.data.name);
                a.warned = a.warned || groundsRead_;
                a.placed = false;
                return;
            }
            a.graph = ground->volume;
            if (a.sliding && ctx.events) ctx.events->push_back({id, kNavSlideEvent, 0.0, std::string(), id});
            if (a.ridePhase == 1 && ctx.events) ctx.events->push_back({id, kNavRideEvent, 0.0, std::string(), id});
            a.sliding = false;
            a.ridePhase = 0, a.rideSeen = false;
            a.at = ground->graph->Node(ground->graph->Nearest(feet));
            a.path.clear();
            a.time = a.duration = 0;
            a.placed = true;
            a.pending = a.hasTarget;
        }
        const auto g = std::find_if(grounds_.begin(), grounds_.end(), [&](const SideGround& x) { return x.volume == a.graph; });
        if (g == grounds_.end()) return;
        if (a.pending && a.hasTarget && !a.stopped && a.duration <= 0) {
            a.pending = false;
            bool ok = false;
            // 止まっている動く床と、待っても来なかった床には乗らない。
            std::vector<int> avoid = a.avoid;
            for (const navigation::SidePlatform& pf : g->graph->Platforms()) {
                if (!platformMoving(pf.id)) avoid.push_back(pf.id);
            }
            a.rideSeen = false;
            a.path = g->graph->FindPath(g->graph->Nearest(a.at), g->graph->Nearest(a.target), &ok, avoid);
            if (!ok) {
                if (!a.warnedTarget) log::Warn("ナビ: 「{}」はそこへ行けません (跳ぶ高さ・距離の中で足場がつながっていません)", e.data.name);
                a.warnedTarget = true;
                a.hasTarget = false;
            } else {
                a.warnedTarget = false;
            }
        }
        const float speed = std::max(0.f, a.speed >= 0 ? a.speed : c.speed);
        float left = ctx.dt;
        const Vec2 before = a.at;
        // 止めた: 跳ぶ・落ちる途中の一歩は着くまで進める (宙で止めない)。
        const auto going = [&] { return !a.stopped || (a.duration > 0 && a.path.front().move != navigation::SideMove::Walk); };
        for (int guard = 0; guard < 64 && left > 0 && !a.path.empty() && going(); ++guard) {
            const navigation::SideStep& s = a.path.front();
            if (s.move == navigation::SideMove::Ride) {
                // 動く床: 乗り場で待つ → 上の面が来たら乗る (床の上を降りる側へ歩く) → 降り場に来たら降りて次の点へ歩く。
                const navigation::SidePlatform* pf = g->graph->Platform(s.platform);
                if (!pf || !scene.Find(s.platform)) {  // (床が無くなった: 探し直す)
                    if (a.ridePhase == 1 && ctx.events) ctx.events->push_back({id, kNavRideEvent, 0.0, std::string(), id});
                    a.ridePhase = 0, a.duration = 0, a.rideSeen = false;
                    a.path.clear();
                    a.pending = a.hasTarget;
                    break;
                }
                const navigation::SideParams& gp = g->graph->Params();
                const Vec2 origin = FromNav(PositionOf(worlds, s.platform));
                const Vec2 top{origin.x + pf->top.x, origin.y + pf->top.y};
                const float level = navigation::SideRideLevel(gp), reach = navigation::SideRideReach(gp, *pf), walk = std::max(speed, 0.1f);
                // 上の面が `at` の高さに来たか (速い床が 1 刻みで通り過ぎたのも)。
                auto reached = [&](Vec2 at) {
                    const float dy = top.y - at.y;
                    const bool crossed = a.rideSeen && (a.rideLast > 0) != (dy > 0);
                    a.rideLast = dy, a.rideSeen = true;
                    return (std::fabs(dy) <= level || crossed) && std::fabs(top.x - at.x) <= reach;
                };
                if (a.ridePhase == 0) {
                    if (!platformMoving(s.platform)) {  // (止まっている床は待たない: 別の道を探す。動き出しても、この行き先の間は乗らない)
                        a.avoid.push_back(s.platform);
                        a.rideSeen = false;
                        a.path.clear();
                        a.pending = a.hasTarget;
                        break;
                    }
                    if (!reached(a.at)) {
                        left = 0;  // (待つ)
                        break;
                    }
                    a.ridePhase = 1, a.rideX = a.at.x - top.x, a.rideSeen = false;
                    a.duration = 1e9f;  // (止めても床の上では止まらない)
                    if (ctx.events) ctx.events->push_back({id, kNavRideEvent, 1.0, std::string(), id});
                }
                if (a.ridePhase == 1) {
                    const float inner = std::max(0.f, pf->half - std::min(gp.radius, pf->half));
                    const float want = std::clamp(s.to.x - top.x, -inner, inner), stepX = walk * left;
                    a.rideX += std::clamp(want - a.rideX, -stepX, stepX);
                    a.at = {top.x + a.rideX, top.y};
                    if (!reached(s.to)) {
                        left = 0;  // (運ばれる)
                        break;
                    }
                    a.ridePhase = 2, a.from = a.at, a.time = 0;
                    a.duration = std::max(1e-4f, std::hypot(s.to.x - a.at.x, s.to.y - a.at.y) / walk);
                    if (ctx.events) ctx.events->push_back({id, kNavRideEvent, 0.0, std::string(), id});
                }
                const float step = std::min(left, a.duration - a.time);
                a.time += step;
                left -= step;
                const float t = std::clamp(a.time / a.duration, 0.f, 1.f);
                a.at = {a.from.x + (s.to.x - a.from.x) * t, a.from.y + (s.to.y - a.from.y) * t};
                if (a.time >= a.duration - 1e-6f) {
                    a.at = s.to;
                    a.duration = 0;
                    a.ridePhase = 0, a.rideSeen = false;
                    a.path.erase(a.path.begin());
                    if (a.pending && !a.path.empty()) a.path.clear();
                }
                continue;
            }
            if (a.duration <= 0) {
                a.from = a.at;
                a.time = 0;
                const float dx = std::fabs(s.to.x - a.from.x), dy = a.from.y - s.to.y;
                const float move = std::max(speed, 0.1f);
                if (s.move == navigation::SideMove::Walk) {
                    a.duration = std::max(1e-4f, std::hypot(dx, dy) / move);
                } else if (s.move == navigation::SideMove::Jump) {
                    a.duration = std::max(0.2f, std::max(dx / move, std::sqrt(2.f * std::max(0.f, s.apex - a.from.y) / kFallGravity) +
                                                                       std::sqrt(2.f * std::max(0.f, s.apex - s.to.y) / kFallGravity)));
                } else if (s.move == navigation::SideMove::Climb) {
                    a.duration = std::max(1e-4f, ClimbTimes(a.from, s, move, std::max(c.climbSpeed, 0.1f)).total);
                } else if (s.move == navigation::SideMove::Slide) {
                    a.slideFrom = a.sliding ? a.slideSpeed : move;
                    a.duration = std::max(1e-4f, SlideTime(std::hypot(dx, dy), a.slideFrom, SlideAccel(a.from, s.to, kFallGravity)));
                } else {
                    a.duration = std::max(dx / move, std::sqrt(2.f * std::max(0.f, dy) / kFallGravity));
                }
                if (s.move == navigation::SideMove::Slide) {
                    if (!a.sliding && ctx.events) ctx.events->push_back({id, kNavSlideEvent, 1.0, std::string(), id});
                    a.sliding = true;
                } else if (s.move == navigation::SideMove::Climb) {
                    if (ctx.events) ctx.events->push_back({id, kNavClimbEvent, 1.0, std::string(), id});
                } else if (s.move != navigation::SideMove::Walk && ctx.events) {
                    ctx.events->push_back({id, kNavJumpEvent, SideJumpNumber(s.move), std::string(), id});
                }
            }
            const float step = std::min(left, a.duration - a.time);
            a.time += step;
            left -= step;
            const float t = std::clamp(a.time / a.duration, 0.f, 1.f);
            if (s.move == navigation::SideMove::Walk) {
                a.at = {a.from.x + (s.to.x - a.from.x) * t, a.from.y + (s.to.y - a.from.y) * t};
            } else if (s.move == navigation::SideMove::Jump) {
                a.at = navigation::SideArc(a.from, s.to, s.apex, t);
            } else if (s.move == navigation::SideMove::Climb) {
                a.at = ClimbAt(a.from, s, ClimbTimes(a.from, s, std::max(speed, 0.1f), std::max(c.climbSpeed, 0.1f)), a.time);
            } else if (s.move == navigation::SideMove::Slide) {
                const float accel = SlideAccel(a.from, s.to, kFallGravity), length = std::hypot(s.to.x - a.from.x, s.to.y - a.from.y);
                const float k = length > 1e-5f ? std::min(1.f, (a.slideFrom * a.time + 0.5f * accel * a.time * a.time) / length) : 1.f;
                a.at = {a.from.x + (s.to.x - a.from.x) * k, a.from.y + (s.to.y - a.from.y) * k};
                a.slideSpeed = a.slideFrom + accel * a.time;
            } else {  // 落ちる・降りる: 横は等速、縦は重力 (足りなければ最後に合わせる)
                const float fall = std::min(a.from.y - s.to.y, 0.5f * kFallGravity * a.time * a.time);
                a.at = {a.from.x + (s.to.x - a.from.x) * t, t >= 1 ? s.to.y : a.from.y - fall};
            }
            if (a.time >= a.duration - 1e-6f) {
                if (s.move == navigation::SideMove::Climb && ctx.events) ctx.events->push_back({id, kNavClimbEvent, 0.0, std::string(), id});
                a.at = s.to;
                a.duration = 0;
                a.path.erase(a.path.begin());
                if (a.pending && !a.path.empty()) a.path.clear();  // (行き先が変わった: 足場に着いた所で探し直す)
                if (a.sliding && (a.path.empty() || a.path.front().move != navigation::SideMove::Slide)) {
                    a.sliding = false;
                    if (ctx.events) ctx.events->push_back({id, kNavSlideEvent, 0.0, std::string(), id});
                }
            }
        }
        if (a.sliding && a.stopped && a.duration <= 0) {  // (止めた: 坂の途中の点で滑るのをやめる)
            a.sliding = false;
            if (ctx.events) ctx.events->push_back({id, kNavSlideEvent, 0.0, std::string(), id});
        }
        if (ctx.dt > 0) a.velocity = {(a.at.x - before.x) / ctx.dt, (a.at.y - before.y) / ctx.dt};
        a.remaining = 0;
        Vec2 prev = a.at;
        for (const navigation::SideStep& s : a.path) a.remaining += std::hypot(s.to.x - prev.x, s.to.y - prev.y), prev = s.to;
        const Vec2 shown{a.at.x, a.at.y + c.footOffset};
        WriteFlat(e, worlds, shown, {}, -1);
        a.written = shown;
        if (a.hasTarget && !a.stopped && !a.pending && a.path.empty()) {
            a.hasTarget = false;
            a.arrived = true;
            a.avoid.clear();
            if (ctx.events) ctx.events->push_back({id, kNavArrivedEvent, 0.0, std::string(), id});
        }
    });
    for (auto it = sideAgents_.begin(); it != sideAgents_.end();) {
        it = seen.count(it->first) ? std::next(it) : sideAgents_.erase(it);
    }
}

void NavWorld::ReadGrids(game_production::SystemContext& ctx, const Worlds& worlds) {
    if (!ctx.registry) return;
    std::vector<const NavGridInfo*> infos;
    for (const auto& i : ctx.registry->Contributions<NavGridInfo>(kNavGridPoint)) infos.push_back(i.item);
    navigation::Hasher h;
    for (const NavGridInfo* i : infos) {
        if (i->version) h.Int(static_cast<int64_t>(i->version(ctx.scene, worlds)));
    }
    if (gridsRead_ && h.Value() == gridsPrint_) return;
    gridsRead_ = true;
    gridsPrint_ = h.Value();
    grids_.clear();
    for (const NavGridInfo* i : infos) {
        if (i->collect) i->collect(ctx.scene, worlds, ctx.assets, grids_);
    }
    if (!gridsLogged_ && !grids_.empty()) {
        gridsLogged_ = true;
        log::Info("ナビ: マス目を読みました ({} 個・{} x {} マス)", grids_.size(), grids_.front().width, grids_.front().height);
    }
    // 道が古いかもしれないので、もう一度頼む。
    for (auto& [id, a] : gridAgents_) {
        if (a.hasTarget) a.pending = true;
    }
}

void NavWorld::StepGridAgents(game_production::SystemContext& ctx, Worlds& worlds) {
    Scene& scene = ctx.scene;
    std::unordered_set<int> seen;
    const std::string type = reflect::TypeOf<NavGridAgent>().name;
    game_production::ForEachComponent(scene, type, [&](SceneEntity& e, Component& comp) {
        const int id = e.data.id;
        if (!seen.insert(id).second || !Transform2DOf(e)) return;
        const NavGridAgent& c = *static_cast<const NavGridAgent*>(comp.value.Get());
        GridAgent& a = gridAgents_[id];
        const Vec2 at = FromNav(PositionOf(worlds, id));
        const NavGridData* g = nullptr;
        for (const NavGridData& x : grids_) {
            if (x.key == a.grid) g = &x;
        }
        // 置く: 初めて・ほかの誰かが動かした・グリッドが無くなった。マスの真ん中に合わせる。
        if (!a.placed || !g || Len({at.x - a.written.x, at.y - a.written.y}) > kMovedFar) {
            reservations_.ReleaseAll(id);
            g = GridAt(at);
            if (!g) {
                if (!a.warned) log::Warn("ナビ: 「{}」はマス目 (タイルマップ) の外にいます", e.data.name);
                a.warned = true;
                a.placed = false;
                return;
            }
            a.grid = g->key;
            a.cell = GridCellOf(*g, at);
            a.path.clear();
            a.progress = 0;
            a.moving = false;
            a.placed = true;
            a.warned = false;
            a.pending = a.hasTarget;
            // (ほかの者がいるマスに置くと予約を持てない: すれ違いがおかしくなるので知らせる。2026-12-04)
            if (!reservations_.Reserve({a.cell}, id)) log::Warn("ナビ: 「{}」を置いたマスには、ほかの動く者がいます (同じマスに 2 人は置けません)", e.data.name);
        }
        const int directions = DirectionsOf(c.directions);
        // ほかの者のマスを避けた道 (`avoid`) か、ふつうの道。
        auto plan = [&](bool avoid) {
            navigation::GridQuery q = QueryOf(*g, directions);
            if (avoid) {
                q.cost = [&, base = q.cost](navigation::GridCell cell) {
                    const int owner = reservations_.Owner(cell);
                    return owner != 0 && owner != id ? 0.f : base(cell);
                };
            }
            const navigation::GridCell start = a.moving && !a.path.empty() ? a.path.front() : a.cell;
            return navigation::FindGridPath(start, GridCellOf(*g, a.target), q);
        };
        if (a.pending && a.hasTarget && !a.stopped) {
            a.pending = false;
            std::vector<navigation::GridCell> path = plan(false);
            if (path.empty()) {
                if (!a.warnedTarget) log::Warn("ナビ: 「{}」はそのマスへ行けません", e.data.name);
                a.warnedTarget = true;
                a.hasTarget = false;
                a.path.resize(a.moving && !a.path.empty() ? 1 : 0);
            } else {
                a.warnedTarget = false;
                if (!a.moving) path.erase(path.begin());  // (動いている間は、今向かっているマスを先頭に残す)
                a.path = std::move(path);
            }
        }
        const float speed = a.speed >= 0 ? a.speed : c.speed;
        float time = ctx.dt * std::max(0.f, std::isfinite(speed) ? speed : 0.f);  // この刻みで進むマス
        Vec2 velocity{0, 0};
        Vec2 shown = GridCellCenter(*g, a.cell);
        for (int guard = 0; guard < 64; ++guard) {
            if (!a.moving) {
                if (a.path.empty() || a.stopped) break;
                if (!reservations_.Reserve(navigation::GridStepCells(a.cell, a.path.front()), id)) {
                    // ふさがっている: 少し待ってから、ほかの者のマスを避けた道を探す。
                    a.waiting += ctx.dt;
                    if (a.waiting > 0.4f && a.hasTarget) {
                        a.waiting = 0;
                        std::vector<navigation::GridCell> path = plan(true);
                        if (path.size() > 1) {
                            path.erase(path.begin());
                            a.path = std::move(path);
                        }
                    }
                    break;
                }
                a.waiting = 0;
                a.moving = true;
                a.progress = 0;
            }
            const navigation::GridCell next = a.path.front();
            const float dx = static_cast<float>(next.x - a.cell.x), dy = static_cast<float>(next.y - a.cell.y);
            const float length = std::max(1e-3f, std::sqrt(dx * dx + dy * dy));  // マスの数
            const Vec2 from = GridCellCenter(*g, a.cell), to = GridCellCenter(*g, next);
            if (ctx.dt > 0) velocity = {(to.x - from.x) / length * time / ctx.dt, (to.y - from.y) / length * time / ctx.dt};
            const float left = (1.f - a.progress) * length;
            if (time < left) {
                a.progress += time / length;
                shown = {from.x + (to.x - from.x) * a.progress, from.y + (to.y - from.y) * a.progress};
                break;
            }
            // 着いた: 通ったマスを放して次へ。
            time -= left;
            for (const navigation::GridCell passed : navigation::GridStepCells(a.cell, next)) {
                if (!(passed == next)) reservations_.Release(passed, id);
            }
            reservations_.Release(a.cell, id);
            a.cell = next;
            a.path.erase(a.path.begin());
            a.moving = false;
            a.progress = 0;
            shown = to;
        }
        WriteFlat(e, worlds, shown, velocity, -1);
        a.written = shown;
        a.velocity = velocity;
        a.remaining = 0;
        Vec2 prev = shown;
        for (const navigation::GridCell cell : a.path) {
            const Vec2 p = GridCellCenter(*g, cell);
            a.remaining += Len({p.x - prev.x, p.y - prev.y});
            prev = p;
        }
        if (a.hasTarget && !a.stopped && !a.pending && a.path.empty() && !a.moving) {
            a.hasTarget = false;
            a.arrived = true;
            if (ctx.events) ctx.events->push_back({id, kNavArrivedEvent, 0.0, std::string(), id});
        }
    });
    for (auto it = gridAgents_.begin(); it != gridAgents_.end();) {
        if (seen.count(it->first)) {
            ++it;
            continue;
        }
        reservations_.ReleaseAll(it->first);
        it = gridAgents_.erase(it);
    }
}

const NavWorld::GridAgent* NavWorld::FindGridAgent(int entity) const {
    const auto it = gridAgents_.find(entity);
    return it != gridAgents_.end() ? &it->second : nullptr;
}

const NavWorld::Agent* NavWorld::FindAgent(int entity) const {
    const auto it = agents_.find(entity);
    return it != agents_.end() ? &it->second : nullptr;
}

bool NavWorld::SetAreaCost(const Scene& scene, std::string_view name, float cost) {
    if (const NavSettings* s = scene.Setting<NavSettings>()) {
        for (const NavAreaKind& a : s->areas) {
            if (a.name == name) {
                costs_[a.id] = std::isfinite(cost) ? std::clamp(cost, 1.f, 1000.f) : 1.f;
                return true;
            }
        }
    }
    if (std::find(warnedNames_.begin(), warnedNames_.end(), name) == warnedNames_.end()) {
        warnedNames_.emplace_back(name);
        log::Warn("ナビ: エリアの種類「{}」がありません", name);
    }
    return false;
}

bool NavWorld::SetAreaOpen(const Scene& scene, std::string_view name, bool open) {
    if (const NavSettings* s = scene.Setting<NavSettings>()) {
        for (const NavAreaKind& a : s->areas) {
            if (a.name == name) {
                open_[a.id] = open;
                return true;
            }
        }
    }
    if (std::find(warnedNames_.begin(), warnedNames_.end(), name) == warnedNames_.end()) {
        warnedNames_.emplace_back(name);
        log::Warn("ナビ: エリアの種類「{}」がありません", name);
    }
    return false;
}

}  // namespace rm::game_x_navigation
