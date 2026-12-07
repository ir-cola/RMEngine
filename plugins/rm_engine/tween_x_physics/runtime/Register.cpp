// つなぎ Tween × 物理 (docs/TWEEN.md 5): Tween が物の位置・回転を動かす間だけ、その剛体をキネマティックにする
// (Tween の口 rm_engine.tween.mover)。物理は Transform の決めた所へ MoveKinematic で運ぶ (テレポートではない:
// 上に乗った物は運ばれ、ぶつかった物は押される。PhysicsWorld の Sync)。全部の Tween が終わると元の動き方に戻す。
//   剛体がある                    動き方を「キネマティック」に (もとからキネマティックなら何もしない)。終わると元へ
//   剛体が無く、コライダーだけ    (動かない物) その間だけキネマティックの剛体を足す。終わると外す
//   物理の「キャラクター」        動かさない (コンソールに 1 回知らせる)
// 変えるのは Play しているシーンのコピーだけ (■ で元に戻る)。

#include "rm_engine/tween_x_physics/runtime/Register.h"

#include "base/Log.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/tween/runtime/TweenTarget.h"

#include <unordered_map>
#include <unordered_set>

namespace rm::tween_x_physics {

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
};
Kept& KeptOf(Scene& scene) { return scene.PlayState<Kept>("rm_engine.tween_x_physics.kept"); }

template <class T>
T* PartOf(SceneEntity& e) {
    game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

bool Allow(Scene& scene, int entity) {
    SceneEntity* e = scene.Find(entity);
    if (!e || !PartOf<physics::Character>(*e)) return true;
    if (KeptOf(scene).told.insert(entity).second) {
        log::Warn("Tween: 「{}」は物理の「キャラクター」なので、位置と回転は Tween で動かしません (キャラクターは簡易移動かスクリプトの rm::Character で動かします)",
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
    if (kept.told.insert(entity).second) log::Info("Tween: 「{}」の剛体を、Tween で動かす間だけキネマティックにします", e->data.name);
}

void End(Scene& scene, int entity) {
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

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const tween::TweenMoverInfo kMover{&Allow, &Begin, &End};
    registry.Contribute(tween::kTweenMoverPoint, kMover);
}

}  // namespace rm::tween_x_physics

RM_RUNTIME_ENTRY(rm_engine, tween_x_physics, rm::tween_x_physics::RegisterRuntime)
