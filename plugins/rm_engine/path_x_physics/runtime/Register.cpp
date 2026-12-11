// つなぎ 道 × 物理 (docs/PATH.md 4 章): 道で物を動かす間だけ、その剛体をキネマティックにする (道の口 rm_engine.path.mover)。
// 物理は Transform の決めた所へ MoveKinematic で運ぶ (テレポートではない: 速さを持つので、ぶつかった物は押される。
// PhysicsWorld の Sync。「乗せる」がしっかりの床だけは速さを持たせずに置く: 下)。道で動かさなくなると (部品が外れた・
// 道が使えなくなった) 元の動き方に戻す。
//   剛体がある                    動き方を「キネマティック」に (もとからキネマティックなら何もしない)。終わると元へ
//   剛体が無く、コライダーだけ    (動かない物) その間だけキネマティックの剛体を足す。終わると外す
//   物理の「キャラクター」        動かさない (コンソールに 1 回知らせる)
// 変えるのは Play しているシーンのコピーだけ (■ で元に戻る)。Tween × 物理と同じ考え。
//
// 動く床に乗せる (部品「道に沿って動く」の「乗せる」。docs/PATH.md 7 章。道が物を置くたびに口の moved で):
//   なし      床は速さを持って動く (押す・押し上げる) が、横には運ばない (物理の KinematicCarry::Slip)
//   物理で    床は速さを持って動く。上の剛体は摩擦で、キャラクターは立っている物の速さで運ばれる (Friction: Jolt のまま)
//   しっかり  床は速さを持たずに置く (Place: 物理では何も運ばない)。上に乗った物 (RidersOn) を、床が動いた分 (位置と回転) だけ
//             同じフレームに動かす (Carry)。床の速さが 0 なので、キャラクターが立っている物の速さで運ばれることはない (1 回だけ運ぶ)
// 道はフレームごと (物理の固定ステップの後) に動く: しっかりは床と乗った物の Transform を同じフレームに書くので、描く所もずれない。

#include "rm_engine/path_x_physics/runtime/Register.h"

#include "base/Log.h"
#include "rm_engine/paths/runtime/PathSpace.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::path_x_physics {

namespace {

using game_production::Scene;
using game_production::SceneEntity;

// この Play で変えた物の、元の動き方 (シーンが持つ: Scene::PlayState)。
struct Kept {
    struct Was {
        bool added = false;  // 剛体を足した (終わると外す)
        physics::Motion motion = physics::Motion::Dynamic;
    };
    std::unordered_map<int, Was> was;
    std::unordered_set<int> told;  // 知らせた物
    bool toldCarry = false;        // しっかり運んだことを知らせた (この Play で最初のもの)
};
Kept& KeptOf(Scene& scene) { return scene.PlayState<Kept>("rm_engine.path_x_physics.kept"); }

template <class T>
T* PartOf(SceneEntity& e) {
    game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

bool Allow(Scene& scene, int entity) {
    SceneEntity* e = scene.Find(entity);
    if (!e || !PartOf<physics::Character>(*e)) return true;
    if (KeptOf(scene).told.insert(entity).second) {
        log::Warn("道: 「{}」は物理の「キャラクター」なので、道に沿って動かしません (キャラクターは簡易移動かスクリプトの rm::Character で動かします)",
                  e->data.name);
    }
    return false;
}

void Begin(Scene& scene, int entity) {
    SceneEntity* e = scene.Find(entity);
    if (!e) return;
    Kept& kept = KeptOf(scene);
    if (physics::Rigidbody* rb = PartOf<physics::Rigidbody>(*e)) {
        if (rb->motion == physics::Motion::Kinematic) return;  // もとからキネマティック: そのまま
        kept.was[entity] = {false, rb->motion};
        rb->motion = physics::Motion::Kinematic;
    } else if (PartOf<physics::Collider>(*e) || PartOf<physics::Collider2D>(*e)) {
        // コライダーだけの (動かない) 物: その間だけキネマティックの剛体を足す (動く床に乗った物も運ばれる)。
        if (!scene.AddComponent(entity, reflect::TypeOf<physics::Rigidbody>())) return;
        e = scene.Find(entity);
        physics::Rigidbody* added = e ? PartOf<physics::Rigidbody>(*e) : nullptr;
        if (!added) return;
        added->motion = physics::Motion::Kinematic;
        kept.was[entity] = {true, physics::Motion::Static};
    } else {
        return;  // 物理の物ではない
    }
    if (kept.told.insert(entity).second) log::Info("道: 「{}」の剛体を、道で動かす間だけキネマティックにします", e->data.name);
}

void End(Scene& scene, int entity) {
    if (physics::PhysicsWorld* world = physics::FindWorldOf(scene)) world->SetKinematicCarry(entity, physics::KinematicCarry::Friction);
    Kept& kept = KeptOf(scene);
    const auto it = kept.was.find(entity);
    if (it == kept.was.end()) return;
    const Kept::Was was = it->second;
    kept.was.erase(it);
    SceneEntity* e = scene.Find(entity);
    if (!e) return;
    if (was.added) {
        scene.RemoveComponent(entity, reflect::TypeOf<physics::Rigidbody>().name);
    } else if (physics::Rigidbody* rb = PartOf<physics::Rigidbody>(*e)) {
        rb->motion = was.motion;
    }
}

physics::WorldFrame FrameOf(const path::PathFrame& f) { return {f.origin, f.x, f.y, f.z}; }

bool Same(const path::PathFrame& a, const path::PathFrame& b) { return a.origin == b.origin && a.x == b.x && a.y == b.y && a.z == b.z; }

// 道が物を置いた: 上に乗った物の運び方を物理に伝え、「しっかり」なら乗った物を床と同じだけ動かす。
void Moved(Scene& scene, int entity, path::PathCarry carry, const path::PathFrame& from, const path::PathFrame& to) {
    SceneEntity* e = scene.Find(entity);
    if (!e || !PartOf<physics::Rigidbody>(*e)) return;  // 物理の物ではない (剛体はキネマティックにしたもの)
    const physics::KinematicCarry how = carry == path::PathCarry::Physics ? physics::KinematicCarry::Friction
                                        : carry == path::PathCarry::Firm  ? physics::KinematicCarry::Place
                                                                          : physics::KinematicCarry::Slip;
    // (物理で = 物理の既定: まだワールドが無ければ何もしなくてよい)
    physics::PhysicsWorld* world = how == physics::KinematicCarry::Friction ? physics::FindWorldOf(scene) : &physics::WorldOf(scene);
    if (!world) return;
    world->SetKinematicCarry(entity, how);
    if (carry != path::PathCarry::Firm || Same(from, to)) return;
    const std::vector<int> riders = world->RidersOn(scene, entity, from.y);
    for (const int rider : riders) world->Carry(scene, rider, FrameOf(from), FrameOf(to));
    Kept& kept = KeptOf(scene);
    if (!riders.empty() && !kept.toldCarry) {
        kept.toldCarry = true;
        const SceneEntity* first = scene.Find(riders.front());
        e = scene.Find(entity);
        log::Info("道: 「{}」が「{}」を乗せて運びました (しっかり。この Play で最初のもの)", e ? e->data.name : std::string(), first ? first->data.name : std::string());
    }
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const path::PathMoverInfo kMover{&Allow, &Begin, &End, &Moved};
    registry.Contribute(path::kPathMoverPoint, kMover);
}

}  // namespace rm::path_x_physics

RM_RUNTIME_ENTRY(rm_engine, path_x_physics, rm::path_x_physics::RegisterRuntime)
