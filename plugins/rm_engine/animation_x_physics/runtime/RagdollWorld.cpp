#include "rm_engine/animation_x_physics/runtime/RagdollWorld.h"

#include "base/Log.h"
#include "rm_engine/animation_x_physics/runtime/Ragdoll.h"
#include "rm_engine/animation_x_physics/runtime/RagdollShape.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_animation/runtime/Animator.h"
#include "rm_engine/game_x_animation/runtime/AnimatorRun.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/JoltAccess.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

// Jolt のヘッダーは /W4 で警告を 0 に保つ対象ではない。
#pragma warning(push, 0)
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Skeleton/Skeleton.h>
#pragma warning(pop)

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rm::animation_x_physics {

namespace {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;
using game_x_animation::Animator;
using game_x_animation::AnimatorRun;
using physics::JoltAccess;
using physics::PhysicsWorld;
using space3d::Mat4;

constexpr char kStatesKey[] = "rm_engine.animation_x_physics.ragdolls";

JPH::Vec3 J(Vec3 v) { return {v.x, v.y, v.z}; }
Vec3 R(JPH::Vec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
JPH::Quat J(space3d::Quat q) { return JPH::Quat(q.x, q.y, q.z, q.w).Normalized(); }
space3d::Quat R(JPH::Quat q) { return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}; }

// Jolt の中の 1 体。物理のワールドが先に消えるとき (OnClose) も、こちらが先に消えるときも、片付けは Release の 1 か所。
struct Doll {
    PhysicsWorld* world = nullptr;  // null: もう片付けた
    uint64_t closeKey = 0;
    JPH::Ref<JPH::RagdollSettings> settings;
    JPH::Ref<JPH::Ragdoll> ragdoll;

    void Release(bool forget) {
        if (!world) return;
        PhysicsWorld& w = *world;
        world = nullptr;
        if (forget) JoltAccess::Forget(w, closeKey);
        if (ragdoll) {
            for (const JPH::BodyID& id : ragdoll->GetBodyIDs()) JoltAccess::Disown(w, id);
            ragdoll->RemoveFromPhysicsSystem();
            ragdoll = nullptr;  // (~Ragdoll が物体を消す)
        }
        settings = nullptr;
    }
    ~Doll() { Release(true); }
};

// 部品「ラグドール」1 つの Play の間のもの。
struct Entry {
    std::shared_ptr<Doll> doll;  // null: 体が無い
    // 体の形 (鍵が変わったら作り直す)。
    std::string shapeKey;
    RagdollShapeResult shape;
    std::vector<Vec3> boneScale;  // 体ごと: 骨のワールドの大きさ (体を作ったとき。体 → 骨の行列に戻すとき掛ける)
    std::vector<float> holdMass;  // 体ごと: その体から下の重さの和 (モーターの強さ)
    bool full = true;             // 全身 (物の位置を腰へ・体の部品を預かる)
    std::vector<Component> stashed;  // 預かった体の部品 (キャラクター・剛体・コライダー)
    float fade = 0, fadeTotal = 0;   // 戻っている途中 (残りの秒数・全部の秒数)
    float fadeOverride = -1;         // スクリプトの Disable の秒数 (負: 部品の欄)
    std::vector<std::pair<std::string, Vec3>> impulses;  // 体ができたら押す
    std::vector<Vec3> lastBone;  // 前のフレームの体の骨のワールドの位置 (体を作るときの速さ)
    bool hasLast = false;
    bool powered = false;  // モーターを入れている
    std::string told;      // 知らせたこと (同じことは 1 度)
    bool seen = false;
};

struct States {
    std::map<int, Entry> entries;
};

States& StatesOf(Scene& scene) { return scene.PlayState<States>(kStatesKey); }
States* FindStates(Scene& scene) { return static_cast<States*>(scene.PlayStatesOf().Slot(kStatesKey).get()); }

template <class T>
T* ComponentOn(SceneEntity& e) {
    Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

bool IsBodyPart(const Component& c) {
    return c.type == reflect::TypeOf<physics::Character>().name || c.type == reflect::TypeOf<physics::Rigidbody>().name ||
           c.type == reflect::TypeOf<physics::Collider>().name;
}

// アニメーターのゲームの間の再生 (まだ骨の行列が無い: null)。
AnimatorRun* ReadyRun(SceneEntity& e) {
    Animator* a = ComponentOn<Animator>(e);
    if (!a || !a->run || a->run->owner != e.data.id || !a->run->skin || a->run->version == 0) return nullptr;
    return a->run.get();
}

float ScaleOf(const Mat4& m) {
    float sum = 0;
    for (int c = 0; c < 3; ++c) sum += std::sqrt(m.m[c][0] * m.m[c][0] + m.m[c][1] * m.m[c][1] + m.m[c][2] * m.m[c][2]);
    return sum > 1e-6f ? sum / 3.f : 1.f;
}

std::string ShapeKey(const Ragdoll& rd, const AnimatorRun& run, float scale) {
    std::string key = std::format("{}|{}|{:.4f}|{:.2f}|", static_cast<const void*>(run.skin.get()), rd.fromBone, scale, rd.totalMass);
    for (const RagdollPart& p : rd.parts) {
        key += std::format("{};{:.4f};{:.4f};{:.3f};{:.2f};{:.2f};{:.2f};{:.2f}|", p.bone, p.radius, p.length, p.mass, p.swing, p.swingSide, p.twist,
                           p.bendCenter);
    }
    return key;
}

void Tell(Entry& en, const SceneEntity& e, std::string why) {
    if (en.told == why) return;
    log::Warn("ラグドール ({}): {}", e.data.name, why);
    en.told = std::move(why);
}

// 体の骨のワールドの行列 (アニメーションの姿勢 `model` の骨の行列から)。
Mat4 BoneWorld(const Mat4& entityWorld, const std::vector<Mat4>& model, int bone) {
    return bone >= 0 && static_cast<size_t>(bone) < model.size() ? entityWorld * model[static_cast<size_t>(bone)] : entityWorld;
}

// 預かった体の部品を返す (物理が次の刻みで、物の位置に作り直す)。
void GiveBack(Scene& scene, int entity, Entry& en) {
    if (en.stashed.empty()) return;
    if (SceneEntity* e = scene.Find(entity)) {
        for (Component& c : en.stashed) e->components.push_back(std::move(c));
    }
    en.stashed.clear();
}

void ClearDrive(Scene& scene, int entity) {
    if (SceneEntity* e = scene.Find(entity)) {
        if (Animator* a = ComponentOn<Animator>(*e); a && a->run) a->run->drive = {};
    }
}

// 体を作る (Play の初め・「ラグドールにする」が入った)。
void Create(game_production::SystemContext& ctx, SceneEntity& e, const Ragdoll& rd, AnimatorRun& run, Entry& en) {
    const RagdollShapeResult& shape = en.shape;
    const size_t n = shape.parts.size();
    PhysicsWorld& world = physics::WorldOf(ctx.scene);
    JPH::PhysicsSystem& system = JoltAccess::System(world);
    const int id = e.data.id;
    // 骨の木 (体の並び。親が先) と、休みの姿勢の体 (骨の位置と向き) とカプセル・関節。
    JPH::Ref<JPH::Skeleton> skeleton = new JPH::Skeleton;
    JPH::Ref<JPH::RagdollSettings> settings = new JPH::RagdollSettings;
    settings->mSkeleton = skeleton;
    settings->mParts.resize(n);
    std::vector<JPH::Mat44> rest(n);
    en.holdMass.assign(n, 0.f);
    for (size_t k = n; k-- > 0;) {
        en.holdMass[k] += shape.parts[k].mass;
        if (const int up = shape.parts[k].parent; up >= 0) en.holdMass[static_cast<size_t>(up)] += en.holdMass[k];
    }
    for (size_t k = 0; k < n; ++k) {
        const PartShape& p = shape.parts[k];
        skeleton->AddJoint(p.name, p.parent);
        const JPH::Vec3 dir = J(p.dir);
        const float half = std::max(p.length * 0.5f - p.radius, 0.f);
        JPH::RefConst<JPH::Shape> core;
        if (half > 0.002f) {
            core = new JPH::CapsuleShape(half, p.radius);
        } else {
            core = new JPH::SphereShape(p.radius);
        }
        JPH::RefConst<JPH::Shape> placed = new JPH::RotatedTranslatedShape(dir * (p.length * 0.5f), JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), dir), core);
        JPH::RagdollSettings::Part& part = settings->mParts[k];
        part.SetShape(placed);
        part.mPosition = JPH::RVec3(J(p.restPosition));
        part.mRotation = J(p.restRotation);
        part.mMotionType = p.kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic;
        part.mObjectLayer = JoltAccess::MovingLayer(world, ctx.scene, id);
        part.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        part.mMassPropertiesOverride.mMass = p.mass;
        part.mFriction = 0.7f;
        part.mRestitution = 0.05f;
        part.mLinearDamping = 0.05f;
        part.mAngularDamping = 0.4f;
        part.mMotionQuality = JPH::EMotionQuality::LinearCast;
        part.mUserData = static_cast<JPH::uint64>(id);
        rest[k] = JPH::Mat44::sRotationTranslation(part.mRotation, J(p.restPosition));
        if (p.parent < 0) continue;
        // 関節: 体の骨の位置で、親の体と。ねじれの軸 = カプセルの向き、面の軸 = 前後に曲がる軸 (この軸のまわりの角度が
        // 「前後」: Jolt の NormalHalfCone)。親の側の軸を曲げの中心だけ回しておく (肘・膝は片側にだけ曲がる)。
        JPH::Ref<JPH::SwingTwistConstraintSettings> c = new JPH::SwingTwistConstraintSettings;
        c->mSpace = JPH::EConstraintSpace::WorldSpace;
        const JPH::Quat restRot = J(p.restRotation);
        const JPH::Vec3 twist = (restRot * dir).Normalized();
        const JPH::Vec3 bend = (restRot * J(p.bend)).Normalized();
        c->mPosition1 = c->mPosition2 = JPH::RVec3(J(p.restPosition));
        c->mTwistAxis2 = twist;
        c->mPlaneAxis2 = bend;
        c->mTwistAxis1 = (JPH::Quat::sRotation(bend, p.bendCenter) * twist).Normalized();
        c->mPlaneAxis1 = bend;
        c->mSwingType = JPH::ESwingType::Cone;
        c->mNormalHalfConeAngle = p.swing;
        c->mPlaneHalfConeAngle = p.swingSide;
        c->mTwistMinAngle = -p.twist;
        c->mTwistMaxAngle = p.twist;
        c->mMaxFrictionTorque = 0.05f * en.holdMass[k];  // (揺れ続けないように少しだけ)
        part.mToParent = c;
    }
    settings->Stabilize();
    settings->DisableParentChildCollisions(rest.data(), 0.f);
    settings->CalculateBodyIndexToConstraintIndex();
    settings->CalculateConstraintIndexToBodyIdxPair();
    JPH::Ragdoll* made = settings->CreateRagdoll(static_cast<JPH::CollisionGroup::GroupID>(0x80000000u | static_cast<uint32_t>(id)),
                                                 static_cast<JPH::uint64>(id), &system);
    if (!made) {
        Tell(en, e, "体を作れませんでした (物理の物体が多すぎます)");
        return;
    }
    auto doll = std::make_shared<Doll>();
    doll->world = &world;
    doll->settings = settings;
    doll->ragdoll = made;
    // 今のアニメーションの姿勢に置く。体の骨の大きさは覚えておく (体 → 骨の行列に戻すとき)。
    const Mat4 entityWorld = game_x_3d::WorldMatrixOf(ctx.scene, id);
    const std::vector<Mat4>& model = run.player.ModelMatrices();
    std::vector<JPH::Mat44> now(n);
    std::vector<Vec3> at(n);
    en.boneScale.assign(n, {1, 1, 1});
    for (size_t k = 0; k < n; ++k) {
        const space3d::BoneTRS trs = space3d::DecomposeTRS(BoneWorld(entityWorld, model, shape.parts[k].bone));
        en.boneScale[k] = trs.s;
        at[k] = trs.t;
        now[k] = JPH::Mat44::sRotationTranslation(J(trs.r), J(trs.t));
    }
    made->SetPose(JPH::RVec3::sZero(), now.data());
    made->AddToPhysicsSystem(JPH::EActivation::Activate);
    JPH::BodyInterface& bi = system.GetBodyInterface();
    for (size_t k = 0; k < n; ++k) {
        const JPH::BodyID body = made->GetBodyID(static_cast<int>(k));
        JoltAccess::Own(world, id, body);
        // 速さ: 前のフレームからの骨の動き (走りながら倒れると、前へ倒れる)。
        if (!shape.parts[k].kinematic && en.hasLast && en.lastBone.size() == n && ctx.dt > 0) {
            Vec3 v{(at[k].x - en.lastBone[k].x) / ctx.dt, (at[k].y - en.lastBone[k].y) / ctx.dt, (at[k].z - en.lastBone[k].z) / ctx.dt};
            const float speed = space3d::Length(v);
            if (speed > 30.f) v = {v.x * 30.f / speed, v.y * 30.f / speed, v.z * 30.f / speed};
            if (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) bi.SetLinearVelocity(body, J(v));
        }
    }
    std::weak_ptr<Doll> weak = doll;
    doll->closeKey = JoltAccess::OnClose(world, [weak] {
        if (auto d = weak.lock()) d->Release(false);
    });
    en.doll = std::move(doll);
    en.full = !shape.partial;
    en.powered = false;
    en.fade = en.fadeTotal = 0;
    en.fadeOverride = -1;
    // 全身: 物の体の部品を預かる (キャラクターの体と重ならない。乗り物の乗り降りと同じ)。
    if (en.full) {
        for (size_t i = 0; i < e.components.size();) {
            if (IsBodyPart(e.components[i])) {
                en.stashed.push_back(std::move(e.components[i]));
                e.components.erase(e.components.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }
    // 先に頼まれた力積。
    for (const auto& [bone, impulse] : std::exchange(en.impulses, {})) AddRagdollImpulse(ctx.scene, id, bone, impulse);
    (void)rd;
    log::Info("ラグドール: 「{}」が体 {} 個で崩れます{}", e.data.name, n, en.full ? "" : " (この骨から下だけ)");
}

// 体を片付けて、その時の姿勢からアニメーションへ戻る。
void Destroy(Scene& scene, int entity, const Ragdoll* rd, Entry& en) {
    if (!en.doll) return;
    en.doll->Release(true);
    en.doll.reset();
    en.powered = false;
    GiveBack(scene, entity, en);
    const float seconds = en.fadeOverride >= 0 ? en.fadeOverride : (rd ? rd->fadeBack : 0.f);
    en.fadeOverride = -1;
    en.fade = en.fadeTotal = std::isfinite(seconds) ? std::max(seconds, 0.f) : 0.f;
    if (en.fadeTotal <= 0) ClearDrive(scene, entity);
}

// 体の位置 → 骨の行列 (物から見た) → アニメーターの外から置く姿勢。全身なら物の位置を腰へ。
void Read(Scene& scene, SceneEntity& e, AnimatorRun& run, Entry& en) {
    const RagdollShapeResult& shape = en.shape;
    const size_t n = shape.parts.size();
    PhysicsWorld& world = *en.doll->world;
    const JPH::BodyInterface& bi = JoltAccess::System(world).GetBodyInterface();
    std::vector<Mat4> worldBones(n);
    for (size_t k = 0; k < n; ++k) {
        JPH::RVec3 p;
        JPH::Quat q;
        bi.GetPositionAndRotation(en.doll->ragdoll->GetBodyID(static_cast<int>(k)), p, q);
        worldBones[k] = space3d::TRSMatrix({R(JPH::Vec3(p)), R(q), k < en.boneScale.size() ? en.boneScale[k] : Vec3{1, 1, 1}});
    }
    const int id = e.data.id;
    if (en.full && n > 0) {
        // 物の位置: 横は根の体 (腰)、縦は腰の下の地面 (自分の体は除く)。見つからなければ腰から休みの姿勢の腰の高さだけ下。
        const Vec3 hip{worldBones[0].m[3][0], worldBones[0].m[3][1], worldBones[0].m[3][2]};
        const auto hit = world.Raycast(hip, {0, -1, 0}, 10.f, id);
        const float ground = hit ? hit->point.y : hip.y - shape.parts[0].restPosition.y;
        if (Component* tc = e.FindComponent(reflect::TypeOf<space3d::Transform>().name); tc && tc->Known()) {
            auto& t = *static_cast<space3d::Transform*>(tc->value.Get());
            const Mat4 parentWorld = game_x_3d::WorldMatrixOf(scene, id, false);
            space3d::WorldPlacement place = space3d::Decompose(space3d::WorldMatrix(parentWorld, t), t.rotation);
            place.position = {hip.x, ground, hip.z};
            t = space3d::FromWorld(t, parentWorld, place);
        }
    }
    const std::optional<Mat4> toModel = space3d::Inverse(game_x_3d::WorldMatrixOf(scene, id));
    if (!toModel) return;
    AnimatorRun::PoseDrive& d = run.drive;
    d.bones.clear();
    d.model.clear();
    for (size_t k = 0; k < n; ++k) {
        if (!shape.parts[k].driven) continue;
        d.bones.push_back(shape.parts[k].bone);
        d.model.push_back(*toModel * worldBones[k]);
    }
    d.weight = 1;
    d.full = en.full;
}

// 毎フレーム覚える、体の骨のワールドの位置 (体を作るときの速さ)。
void Remember(Scene& scene, int id, const AnimatorRun& run, Entry& en) {
    const Mat4 entityWorld = game_x_3d::WorldMatrixOf(scene, id);
    const std::vector<Mat4>& model = run.player.ModelMatrices();
    en.lastBone.resize(en.shape.parts.size());
    for (size_t k = 0; k < en.shape.parts.size(); ++k) {
        const Mat4 m = BoneWorld(entityWorld, model, en.shape.parts[k].bone);
        en.lastBone[k] = {m.m[3][0], m.m[3][1], m.m[3][2]};
    }
    en.hasLast = true;
}

void StepOne(game_production::SystemContext& ctx, int id, Entry& en) {
    Scene& scene = ctx.scene;
    SceneEntity* e = scene.Find(id);
    Ragdoll* rd = e ? ComponentOn<Ragdoll>(*e) : nullptr;
    if (!e || !rd) return;
    if (!ComponentOn<Animator>(*e)) {
        Tell(en, *e, "同じ物にアニメーター (と骨のあるモデル) がありません");
        return;
    }
    AnimatorRun* run = ReadyRun(*e);
    if (!run) return;  // (まだ読んでいない・読めない: アニメーターが知らせる)
    if (en.doll && !en.doll->world) en.doll.reset();  // (物理のワールドが先に片付けた: 新しいワールドで作り直す)
    // 体の形: 欄・モデル・大きさが変わったら作り直す (体があれば作り直す)。
    const float scale = ScaleOf(game_x_3d::WorldMatrixOf(scene, id));
    if (const std::string key = ShapeKey(*rd, *run, scale); key != en.shapeKey) {
        const bool had = en.doll != nullptr;
        if (had) {
            en.doll->Release(true);
            en.doll.reset();
            GiveBack(scene, id, en);
        }
        en.shapeKey = key;
        en.shape = BuildShape(*run->skin, rd->parts, scale, rd->fromBone, rd->totalMass);
        en.hasLast = false;
        for (const std::string& problem : en.shape.problems) log::Warn("ラグドール ({}): {}", e->data.name, problem);
        if (en.shape.parts.empty()) Tell(en, *e, "体を作れる骨がありません");
    }
    const bool want = rd->active && !en.shape.parts.empty();
    if (want && !en.doll) {
        Create(ctx, *e, *rd, *run, en);
        e = scene.Find(id);  // (部品を預かった: 部品の場所が変わった)
        rd = e ? ComponentOn<Ragdoll>(*e) : nullptr;
        if (!e || !rd) return;
    } else if (!want && en.doll) {
        Destroy(scene, id, rd, en);
    }
    if (en.doll && en.doll->world) {
        Read(scene, *e, *run, en);
    } else if (en.doll) {
        en.doll.reset();  // (物理のワールドが先に片付けた)
    } else if (en.fadeTotal > 0) {
        en.fade -= ctx.dt;
        if (en.fade <= 0) {
            en.fade = en.fadeTotal = 0;
            run->drive = {};
        } else {
            run->drive.weight = en.fade / en.fadeTotal;
        }
    }
    if (!en.doll) Remember(scene, id, *run, en);
}

}  // namespace

void RunRagdolls(game_production::SystemContext& ctx) {
    // (部品を預かると物の部品の並びが変わる: 先に物の番号を集めてから 1 つずつ)
    std::vector<int> ids;
    game_production::ForEachComponent(ctx.scene, reflect::TypeOf<Ragdoll>().name, [&](SceneEntity& e, Component& c) {
        if (c.Known()) ids.push_back(e.data.id);
    });
    States* found = FindStates(ctx.scene);
    if (ids.empty() && (!found || found->entries.empty())) return;
    States& states = StatesOf(ctx.scene);
    for (auto& [id, en] : states.entries) en.seen = false;
    for (const int id : ids) {
        Entry& en = states.entries[id];
        en.seen = true;
        StepOne(ctx, id, en);
    }
    // 部品が外された・物が消えた: 体を片付け、預かった部品を返す。
    for (auto it = states.entries.begin(); it != states.entries.end();) {
        if (it->second.seen) {
            ++it;
            continue;
        }
        if (it->second.doll) {
            it->second.doll->Release(true);
            it->second.doll.reset();
        }
        GiveBack(ctx.scene, it->first, it->second);
        ClearDrive(ctx.scene, it->first);
        it = states.entries.erase(it);
    }
}

void RunRagdollsFixed(game_production::SystemContext& ctx) {
    States* states = FindStates(ctx.scene);
    if (!states) return;
    for (auto& [id, en] : states->entries) {
        if (!en.doll || !en.doll->world || !en.doll->ragdoll) continue;
        SceneEntity* e = ctx.scene.Find(id);
        Ragdoll* rd = e ? ComponentOn<Ragdoll>(*e) : nullptr;
        AnimatorRun* run = e ? ReadyRun(*e) : nullptr;
        if (!rd || !run) continue;
        const bool powered = rd->motion == RagdollMotion::Powered && rd->strength > 0;
        const bool anchors = en.shape.partial;
        if (!powered && !anchors && !en.powered) continue;
        // 目標: アニメーションの姿勢 (外から置く前のもの)。
        const std::vector<Mat4>& model = !run->drive.before.empty() ? run->drive.before : run->player.ModelMatrices();
        const Mat4 entityWorld = game_x_3d::WorldMatrixOf(ctx.scene, id);
        const size_t n = en.shape.parts.size();
        std::vector<space3d::BoneTRS> want(n);
        for (size_t k = 0; k < n; ++k) want[k] = space3d::DecomposeTRS(BoneWorld(entityWorld, model, en.shape.parts[k].bone));
        JPH::Ragdoll& doll = *en.doll->ragdoll;
        JPH::BodyInterface& bi = JoltAccess::System(*en.doll->world).GetBodyInterface();
        // 上の端 (一部だけ): アニメーションの骨へ。
        for (size_t k = 0; k < n && ctx.dt > 0; ++k) {
            if (en.shape.parts[k].kinematic) bi.MoveKinematic(doll.GetBodyID(static_cast<int>(k)), JPH::RVec3(J(want[k].t)), J(want[k].r), ctx.dt);
        }
        // モーター: 親の体から見た子の体の向き = アニメーションの姿勢のもの。
        const float strength = powered ? std::clamp(rd->strength, 0.f, 1.f) : 0.f;
        for (size_t k = 0; k < n; ++k) {
            const PartShape& p = en.shape.parts[k];
            if (p.parent < 0 || p.kinematic) continue;
            const int ci = en.doll->settings->GetConstraintIndexForBodyIndex(static_cast<int>(k));
            if (ci < 0) continue;
            JPH::TwoBodyConstraint* c = doll.GetConstraint(ci);
            if (!c || c->GetSubType() != JPH::EConstraintSubType::SwingTwist) continue;
            auto* st = static_cast<JPH::SwingTwistConstraint*>(c);
            if (!powered) {
                st->SetSwingMotorState(JPH::EMotorState::Off);
                st->SetTwistMotorState(JPH::EMotorState::Off);
                continue;
            }
            // 強さ: その体から下の重さを、体の長さの 4 倍の腕で支えられるくらい (1 のとき)。
            const float torque = strength * en.holdMass[k] * 9.81f * std::max(p.length, 0.1f) * 4.f;
            for (JPH::MotorSettings* m : {&st->GetSwingMotorSettings(), &st->GetTwistMotorSettings()}) {
                m->mSpringSettings.mFrequency = 4.f + 16.f * strength;
                m->mSpringSettings.mDamping = 1.f;
                m->SetTorqueLimit(torque);
            }
            const JPH::Quat parent = J(want[static_cast<size_t>(p.parent)].r);
            const JPH::Quat child = J(want[k].r);
            st->SetSwingMotorState(JPH::EMotorState::Position);
            st->SetTwistMotorState(JPH::EMotorState::Position);
            st->SetTargetOrientationBS((parent.Conjugated() * child).Normalized());
        }
        if (powered) doll.Activate();
        en.powered = powered;
    }
}

bool RagdollActive(Scene& scene, int entity) {
    States* states = FindStates(scene);
    if (!states) return false;
    const auto it = states->entries.find(entity);
    return it != states->entries.end() && it->second.doll && it->second.doll->world;
}

bool EnableRagdoll(Scene& scene, int entity, bool on, float fade) {
    SceneEntity* e = scene.Find(entity);
    Ragdoll* rd = e ? ComponentOn<Ragdoll>(*e) : nullptr;
    if (!rd) return false;
    rd->active = on;
    if (!on) StatesOf(scene).entries[entity].fadeOverride = std::isfinite(fade) ? fade : -1.f;
    return true;
}

bool AddRagdollImpulse(Scene& scene, int entity, std::string_view bone, Vec3 impulse) {
    if (!std::isfinite(impulse.x) || !std::isfinite(impulse.y) || !std::isfinite(impulse.z)) return false;
    SceneEntity* e = scene.Find(entity);
    Ragdoll* rd = e ? ComponentOn<Ragdoll>(*e) : nullptr;
    if (!rd) return false;
    Entry& en = StatesOf(scene).entries[entity];
    if (!en.doll || !en.doll->world) {
        if (!rd->active) return false;
        en.impulses.emplace_back(std::string(bone), impulse);  // (次のフレームに体を作ったら)
        return true;
    }
    JPH::BodyInterface& bi = JoltAccess::System(*en.doll->world).GetBodyInterface();
    const std::vector<PartShape>& parts = en.shape.parts;
    float total = 0;
    for (const PartShape& p : parts) total += p.kinematic ? 0.f : p.mass;
    bool any = false;
    for (size_t k = 0; k < parts.size(); ++k) {
        if (parts[k].kinematic || (!bone.empty() && !SameBone(parts[k].name, bone))) continue;
        const float share = bone.empty() && total > 0 ? parts[k].mass / total : 1.f;
        bi.AddImpulse(en.doll->ragdoll->GetBodyID(static_cast<int>(k)), J(Vec3{impulse.x * share, impulse.y * share, impulse.z * share}));
        any = true;
    }
    return any;
}

std::optional<bool> RagdollResting(Scene& scene, int entity) {
    if (!RagdollActive(scene, entity)) return std::nullopt;
    const Entry& en = FindStates(scene)->entries.at(entity);
    const JPH::BodyInterface& bi = JoltAccess::System(*en.doll->world).GetBodyInterface();
    for (size_t k = 0; k < en.shape.parts.size(); ++k) {
        if (en.shape.parts[k].kinematic) continue;
        const JPH::BodyID body = en.doll->ragdoll->GetBodyID(static_cast<int>(k));
        if (!bi.IsActive(body)) continue;
        if (bi.GetLinearVelocity(body).Length() > 0.2f || bi.GetAngularVelocity(body).Length() > 0.6f) return false;
    }
    return true;
}

std::optional<bool> RagdollFaceUp(Scene& scene, int entity) {
    if (!RagdollActive(scene, entity)) return std::nullopt;
    const Entry& en = FindStates(scene)->entries.at(entity);
    if (en.shape.parts.empty()) return std::nullopt;
    const PartShape& root = en.shape.parts[0];
    const JPH::BodyInterface& bi = JoltAccess::System(*en.doll->world).GetBodyInterface();
    // 腰の骨の空間での「モデルの前」を、今の腰の向きで回す。
    const JPH::Vec3 frontLocal = J(root.restRotation).Conjugated() * JPH::Vec3::sAxisZ();
    const JPH::Vec3 front = bi.GetRotation(en.doll->ragdoll->GetBodyID(0)) * frontLocal;
    return front.GetY() > 0;
}

size_t RagdollBodies(Scene& scene, int entity) {
    return RagdollActive(scene, entity) ? FindStates(scene)->entries.at(entity).doll->ragdoll->GetBodyCount() : 0;
}

std::optional<Vec3> RagdollBonePosition(Scene& scene, int entity, std::string_view bone) {
    if (!RagdollActive(scene, entity)) return std::nullopt;
    const Entry& en = FindStates(scene)->entries.at(entity);
    const JPH::BodyInterface& bi = JoltAccess::System(*en.doll->world).GetBodyInterface();
    for (size_t k = 0; k < en.shape.parts.size(); ++k) {
        if (SameBone(en.shape.parts[k].name, bone)) return R(JPH::Vec3(bi.GetPosition(en.doll->ragdoll->GetBodyID(static_cast<int>(k)))));
    }
    return std::nullopt;
}

}  // namespace rm::animation_x_physics
