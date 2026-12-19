#include "rm_engine/game_production/runtime/Checkpoint.h"

#include "rm_engine/game_production/runtime/Globals.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <cmath>
#include <format>
#include <limits>
#include <numbers>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rm::game_production {

namespace {

Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Times(Vec3 v, float k) { return {v.x * k, v.y * k, v.z * k}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
// 長さ 1 に。長さが無い (または数でない) ときは `fallback`。
Vec3 Unit(Vec3 v, Vec3 fallback) {
    const float n = std::sqrt(Dot(v, v));
    return n > 1e-6f && std::isfinite(n) ? Times(v, 1 / n) : fallback;
}
// 半分の大きさ (向きは問わない。数でない値は 0)。
float Half(float size, float scale) {
    const float h = std::fabs(size * scale) * 0.5f;
    return std::isfinite(h) ? h : 0.0f;
}

}  // namespace

CheckpointBox MakeCheckpointBox(const Pose& pose, Vec3 scale, Vec3 size, float turnZ) {
    CheckpointBox b;
    b.center = pose.position;
    const Vec3 forward = Unit(pose.forward, {0, 0, 1});
    const Vec3 up = Unit(Sub(pose.up, Times(forward, Dot(pose.up, forward))), {0, 1, 0});
    Vec3 right = Unit(Cross(up, forward), {1, 0, 0});
    Vec3 top = up;
    if (turnZ != 0 && std::isfinite(turnZ)) {  // 2D: 画面の上で反時計回り
        const float r = turnZ * std::numbers::pi_v<float> / 180;
        right = {std::cos(r), std::sin(r), 0};
        top = {-std::sin(r), std::cos(r), 0};
    }
    b.axis[0] = right;
    b.axis[1] = top;
    b.axis[2] = forward;
    b.half = {Half(size.x, scale.x), Half(size.y, scale.y), Half(size.z, scale.z)};
    return b;
}

bool InsideCheckpointBox(const CheckpointBox& box, Vec3 point) {
    const Vec3 d = Sub(point, box.center);
    const float half[3] = {box.half.x, box.half.y, box.half.z};
    for (int i = 0; i < 3; ++i) {
        if (!(std::fabs(Dot(d, box.axis[i])) <= half[i] + 1e-5f)) return false;  // (数でない位置: 外)
    }
    return true;
}

GhostPose RespawnPose(const GhostPose& checkpoint, const GhostPose& now, bool face) {
    return {checkpoint.position, face ? checkpoint.rotation : now.rotation, now.scale};
}

bool CheckpointTakes(bool hasCurrent, bool sameAsCurrent, int currentOrder, int order) {
    if (!hasCurrent) return true;
    if (sameAsCurrent) return false;
    return order >= currentOrder;
}

std::optional<CheckpointBox> CheckpointBoxOf(const RuntimeRegistry& registry, const Scene& scene, int entity, Vec3 size, std::string* space) {
    for (const auto& c : registry.Contributions<PlaceInfo>(kPlacePoint)) {
        Pose pose;
        if (!c.item->pose || !c.item->pose(scene, entity, pose)) continue;
        GhostPose g;  // 大きさと、2D の回転 (2D の Pose は回らない)
        const bool has = c.item->ghostRead && c.item->ghostRead(scene, entity, g);
        const bool flat = std::string_view(c.item->space) == "2d";
        if (space) *space = c.item->space;
        return MakeCheckpointBox(pose, has ? g.scale : Vec3{1, 1, 1}, size, flat && has ? g.rotation.z : 0.0f);
    }
    return std::nullopt;
}

// --- 遊んでいる間 -----------------------------------------------------------------------------------

namespace {

void Send(ScriptWorld& w, const char* name, int sender, int order, const std::string& text, int entity, int target) {
    QueuedEvent q;
    q.name = name;
    q.sender = sender;
    q.number = order;
    q.text = text;
    q.entity = entity;
    q.scope = 1;
    q.target = target;
    w.events.push_back(std::move(q));
}

}  // namespace

void CheckpointState::Frame(Scene& scene, ScriptWorld& w) {
    if (!w.registry) return;
    Scene* const was = std::exchange(w.scene, &scene);
    // Respawn が頼んだシーンに切り替わった: 戻す物を置く (同じ id、無ければ同じタグの最初の物)。
    if (pending_ && switched_) {
        const Pending p = *std::exchange(pending_, std::nullopt);
        int id = 0;
        if (const SceneEntity* e = scene.Find(p.entity); e && (p.tag.empty() || e->data.tag == p.tag)) id = p.entity;
        for (const TreeEntry& t : scene.TreeOrder()) {
            if (id || p.tag.empty()) break;
            if (t.entity->data.tag == p.tag) id = t.entity->data.id;
        }
        if (!id || !Place(scene, w, id)) {
            if (w.log) w.log(1, std::format("Checkpoint::Respawn: 切り替えたシーンに戻す物 (タグ「{}」) がありません", p.tag));
        }
    }
    switched_ = false;

    // 通る物 (有効な物) をタグごとに。
    std::unordered_map<std::string, std::vector<int>> tagged;
    for (const TreeEntry& t : scene.TreeOrder()) {
        if (t.activeInHierarchy && !t.entity->data.tag.empty()) tagged[t.entity->data.tag].push_back(t.entity->data.id);
    }
    struct Enter {
        int checkpoint;
        Checkpoint settings;
        int by;
    };
    std::vector<Enter> entered;
    std::set<std::pair<int, int>> now;
    ForEachComponent(scene, reflect::TypeOf<Checkpoint>().name, [&](SceneEntity& e, Component& c) {
        const Checkpoint& cp = *static_cast<const Checkpoint*>(c.value.Get());
        const auto who = tagged.find(cp.tag);
        if (who == tagged.end()) return;
        const auto box = CheckpointBoxOf(*w.registry, scene, e.data.id, cp.size);
        if (!box) return;
        for (const int id : who->second) {
            Pose at;
            if (id == e.data.id || !EntityPose(*w.registry, scene, id, at) || !InsideCheckpointBox(*box, at.position)) continue;
            if (!now.insert({e.data.id, id}).second) continue;  // (1 つの物の 2 つ目の部品: 1 つ目のもの)
            if (!inside_.contains({e.data.id, id})) entered.push_back({e.data.id, cp, id});
        }
    });
    inside_ = std::move(now);
    for (const Enter& in : entered) {
        const bool same = current_ && current_->scene == w.sceneIndex && current_->entity == in.checkpoint;
        if (CheckpointTakes(current_.has_value(), same, current_ ? current_->order : 0, in.settings.order)) {
            Reach(scene, w, in.checkpoint, in.settings, in.by);
        }
    }
    w.scene = was;
}

void CheckpointState::Reach(Scene& scene, ScriptWorld& w, int checkpoint, const Checkpoint& c, int by) {
    CheckpointReached r;
    r.scene = w.sceneIndex;
    r.entity = checkpoint;
    if (const SceneEntity* e = scene.Find(checkpoint)) r.name = e->data.name;
    r.order = c.order;
    r.face = c.face;
    r.restore = c.world == CheckpointWorld::Restore;
    if (!ReadGhostPose(*w.registry, scene, checkpoint, r.pose)) return;
    // 覚える世界と自動のセーブは同じ物 (rm::Save::WriteWorld と同じ)。
    std::optional<json::Value> world;
    if (r.restore || c.autoSave) world = CaptureScriptWorld(w);
    if (r.restore && world) {
        r.saved = w.globals.ToSave(json::Value());
        r.saved.Set(kWorldSaveKey, *world);
    }
    if (c.autoSave && world) {
        std::string why;
        if (!WriteSave(w.globals, w.saveFolder, c.slot, &why, &*world) && w.log) {
            w.log(1, std::format("チェックポイント「{}」: 自動でセーブできませんでした: {}", r.name, why));
        }
    }
    current_ = std::move(r);
    Send(w, "CheckpointReached", checkpoint, c.order, current_->name, by, checkpoint);
    Send(w, "CheckpointReached", checkpoint, c.order, current_->name, by, by);
}

bool CheckpointState::Place(Scene& scene, ScriptWorld& w, int entity) {
    if (!current_ || !w.registry) return false;
    GhostPose now;
    if (!ReadGhostPose(*w.registry, scene, entity, now)) return false;
    if (!WriteGhostPose(*w.registry, scene, entity, RespawnPose(current_->pose, now, current_->face))) return false;
    const int checkpoint = current_->scene == w.sceneIndex ? current_->entity : 0;
    Send(w, "Respawned", checkpoint, current_->order, current_->name, checkpoint, entity);
    return true;
}

void CheckpointState::SceneSwitched() {
    switched_ = true;
    inside_.clear();
}

bool CheckpointState::Respawn(ScriptWorld& w, int entity) {
    if (!current_ || !w.scene || !w.registry) return false;
    const SceneEntity* e = w.scene->Find(entity);
    if (!e) return false;
    const Pending ask{entity, e->data.tag};
    if (current_->restore && current_->saved.IsObject()) {
        if (!AskSavedWorld(w, current_->saved, "Checkpoint::Respawn")) return false;
    } else if (current_->scene != w.sceneIndex) {
        if (current_->scene < 0 || !AskScene(w, current_->scene, nullptr)) return false;
    } else {
        return Place(*w.scene, w, entity);
    }
    pending_ = ask;  // (切り替えた後の Frame で置く)
    switched_ = false;
    return true;
}

void CheckpointState::Clear() {
    current_.reset();
    pending_.reset();
}

int CheckpointState::CurrentEntity(const ScriptWorld& w) const { return current_ && current_->scene == w.sceneIndex ? current_->entity : 0; }

// --- サービスとスクリプト ---------------------------------------------------------------------------

namespace {

class CheckpointService final : public PlayService {
public:
    void Frame(const PlayFrame& f) override {
        if (f.world) state.Frame(f.scene, *f.world);
    }
    void SceneSwitched(std::span<const int> kept) override {
        (void)kept;
        state.SceneSwitched();
    }
    CheckpointState state;
};

ScriptWorld& W(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }
int Id(RmEntityId e) { return e > 0 && e <= static_cast<RmEntityId>(std::numeric_limits<int>::max()) ? static_cast<int>(e) : 0; }

int ApiRespawn(void* ctx, RmEntityId e) {
    ScriptWorld& w = W(ctx);
    CheckpointState* s = CheckpointStateOf(w);
    return s && s->Respawn(w, Id(e)) ? 1 : 0;
}
int ApiReached(void* ctx) {
    const CheckpointState* s = CheckpointStateOf(W(ctx));
    return s && s->Current() ? 1 : 0;
}
RmEntityId ApiCurrent(void* ctx) {
    const ScriptWorld& w = W(ctx);
    const CheckpointState* s = CheckpointStateOf(w);
    return s ? static_cast<RmEntityId>(s->CurrentEntity(w)) : 0;
}
void ApiClear(void* ctx) {
    if (CheckpointState* s = CheckpointStateOf(W(ctx))) s->Clear();
}
constexpr RmCheckpointApi kTable{&ApiRespawn, &ApiReached, &ApiCurrent, &ApiClear};

}  // namespace

std::unique_ptr<PlayService> CreateCheckpointService(const PlayHost& host) {
    (void)host;
    return std::make_unique<CheckpointService>();
}

CheckpointState* CheckpointStateOf(const ScriptWorld& world) {
    PlayService* s = world.services ? world.services->Find(kCheckpointServiceName) : nullptr;
    return s ? &static_cast<CheckpointService*>(s)->state : nullptr;
}

const ScriptApiPart& ScriptCheckpointPart() {
    static const ScriptApiPart part{RM_PART_CHECKPOINT, RM_PART_CHECKPOINT_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_production
