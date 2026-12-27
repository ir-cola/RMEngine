// ラグドール (docs/RAGDOLL.md) のテスト: 骨の名前の役・外から置く姿勢 (animation3d::DriveModelPose)・骨から作る (AutoParts)・
// 体の形 (BuildShape: 一部だけ)・Play の間 (崩れる・物の位置が腰へ・体の部品を預かって返す・フェードで戻る・一部だけ・
// 姿勢を追う・光線がその物に当たる・物理のワールドが先に消えても崩れない)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/animation3d/runtime/Pose.h"
#include "rm_engine/animation_x_physics/runtime/Ragdoll.h"
#include "rm_engine/animation_x_physics/runtime/RagdollShape.h"
#include "rm_engine/animation_x_physics/runtime/RagdollWorld.h"
#include "rm_engine/animation_x_physics/runtime/Register.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/MeshPose.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_animation/runtime/AnimationSystem.h"
#include "rm_engine/game_x_animation/runtime/Animator.h"
#include "rm_engine/game_x_animation/runtime/AnimatorRun.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace rm;
using animation_x_physics::BoneRole;
using game_production::Scene;

namespace {

constexpr float kStep = 1.f / 60.f;

template <class T>
T* Find(Scene& s, int id) {
    game_production::Component* c = s.Find(id)->FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}
template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *Find<T>(s, id);
}

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
Vec3 Pos(const space3d::Mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }

// T の形の人 (Mixamo の名前。前は +Z、左は +X。腰は 1 m の高さ)。
std::shared_ptr<space3d::SkinData> Mannequin() {
    auto skin = std::make_shared<space3d::SkinData>();
    auto& bones = skin->skeleton.bones;
    auto add = [&](const char* name, int parent, Vec3 t) {
        space3d::Bone b;
        b.name = std::string("mixamorig:") + name;
        b.parent = parent;
        b.rest.t = t;
        bones.push_back(b);
        return static_cast<int>(bones.size()) - 1;
    };
    const int hips = add("Hips", -1, {0, 1.0f, 0});
    const int spine = add("Spine", hips, {0, 0.1f, 0});
    const int spine1 = add("Spine1", spine, {0, 0.12f, 0});
    const int spine2 = add("Spine2", spine1, {0, 0.12f, 0});
    const int neck = add("Neck", spine2, {0, 0.15f, 0});
    const int head = add("Head", neck, {0, 0.1f, 0});
    add("HeadTop_End", head, {0, 0.2f, 0});
    for (const float sx : {1.f, -1.f}) {
        const char* side = sx > 0 ? "Left" : "Right";
        const int sh = add((std::string(side) + "Shoulder").c_str(), spine2, {0.05f * sx, 0.1f, 0});
        const int arm = add((std::string(side) + "Arm").c_str(), sh, {0.1f * sx, 0, 0});
        const int fore = add((std::string(side) + "ForeArm").c_str(), arm, {0.28f * sx, 0, 0});
        const int hand = add((std::string(side) + "Hand").c_str(), fore, {0.25f * sx, 0, 0});
        add((std::string(side) + "HandMiddle1").c_str(), hand, {0.1f * sx, 0, 0});
    }
    for (const float sx : {1.f, -1.f}) {
        const char* side = sx > 0 ? "Left" : "Right";
        const int up = add((std::string(side) + "UpLeg").c_str(), hips, {0.1f * sx, -0.05f, 0});
        const int leg = add((std::string(side) + "Leg").c_str(), up, {0, -0.45f, 0});
        const int foot = add((std::string(side) + "Foot").c_str(), leg, {0, -0.42f, 0});
        add((std::string(side) + "ToeBase").c_str(), foot, {0, -0.05f, 0.12f});
    }
    return skin;
}

std::shared_ptr<std::vector<space3d::Clip>> StillClips() {
    auto clips = std::make_shared<std::vector<space3d::Clip>>();
    space3d::Clip idle;
    idle.name = "Idle";
    idle.duration = 1;
    idle.rate = 10;
    idle.frames = space3d::ClipFrames(1, 10);
    clips->push_back(idle);
    return clips;
}

const animation_x_physics::PartShape* PartNamed(const std::vector<animation_x_physics::PartShape>& parts, std::string_view name) {
    for (const auto& p : parts) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

struct World {
    Scene scene;
    int hero = 0;
    game_production::SystemRunner runner;
    RuntimeRegistry registry;
    std::shared_ptr<space3d::SkinData> skin;
    std::shared_ptr<std::vector<space3d::Clip>> clips;
    void Run(int frames) {
        for (int i = 0; i < frames; ++i) runner.Advance(scene, kStep, kStep);
    }
};

// 床と、キャラクター・メッシュ・アニメーター・ラグドールを持つ人。
void Setup(World& w, bool active) {
    Scene& s = w.scene;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Character>(),
                         &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<game_x_animation::Animator>(),
                         &reflect::TypeOf<animation_x_physics::Ragdoll>()});
    s.SetSettingTypes({&reflect::TypeOf<physics::PhysicsSettings>()});
    const int floor = s.Create("floor");
    Add<space3d::Transform>(s, floor).position = {0, -0.5f, 0};
    Add<physics::Collider>(s, floor).size = {200, 1, 200};
    w.hero = s.Create("hero");
    Add<space3d::Transform>(s, w.hero).position = {0, 0.05f, 0};
    Add<physics::Character>(s, w.hero);
    auto& mr = Add<game_x_3d::MeshRenderer>(s, w.hero);
    mr.shape = game_x_3d::MeshShape::Model;
    mr.model.guid = "a1a1a1a1b2b2b2b2c3c3c3c3d4d4d4d4";
    auto& an = Add<game_x_animation::Animator>(s, w.hero);
    an.clip = "Idle";
    Add<animation_x_physics::Ragdoll>(s, w.hero).active = active;
    w.skin = Mannequin();
    w.clips = StillClips();
    game_x_animation::AnimatorRun& run = game_x_animation::RunOf(an, w.hero);
    run.model = mr.model.guid;  // (読んだものとしてつなぐ)
    game_x_animation::BindModel(run, w.skin, w.clips);

    static const game_production::SystemInfo kPhysics{"物理", game_production::SystemPhase::Fixed, 0, &physics::RunPhysics};
    static const game_production::SystemInfo kBefore{"ラグドール (前)", game_production::SystemPhase::Fixed, -2, &animation_x_physics::RunRagdollsFixed};
    static const game_production::SystemInfo kDolls{"ラグドール", game_production::SystemPhase::Frame, 95, &animation_x_physics::RunRagdolls};
    static const game_production::SystemInfo kAnim{"アニメーション", game_production::SystemPhase::Frame, 100, &game_x_animation::RunAnimation};
    static const game_production::SystemInfo* list[] = {&kBefore, &kPhysics, &kDolls, &kAnim};
    w.runner.SetSystems(list);
    animation_x_physics::RegisterRuntime(w.registry);
    w.runner.SetRegistry(&w.registry);
}

game_x_animation::AnimatorRun& RunOf(World& w) { return *Find<game_x_animation::Animator>(w.scene, w.hero)->run; }

}  // namespace

RM_TEST(Ragdoll_RoleNames) {
    CHECK(animation_x_physics::SameBone("mixamorig:Head", "Head") && animation_x_physics::SameBone("Head", "Head"));
    CHECK(animation_x_physics::SameBone("Armature|Spine", "Spine") && !animation_x_physics::SameBone("mixamorig:HeadTop_End", "End"));
    CHECK(!animation_x_physics::SameBone("mixamorig:LeftHead", "Head") && !animation_x_physics::SameBone("Head", ""));
    int side = 0;
    CHECK(animation_x_physics::RoleOf("mixamorig:LeftForeArm", &side) == BoneRole::LowerArm && side == -1);
    CHECK(animation_x_physics::RoleOf("J_Bip_R_UpperLeg", &side) == BoneRole::UpperLeg && side == 1);
    CHECK(animation_x_physics::RoleOf("calf_l", &side) == BoneRole::LowerLeg && side == -1);
    CHECK(animation_x_physics::RoleOf("thigh.R", &side) == BoneRole::UpperLeg && side == 1);
    CHECK(animation_x_physics::RoleOf("Bip01 L Thigh") == BoneRole::UpperLeg);
    CHECK(animation_x_physics::RoleOf("mixamorig:LeftUpLeg") == BoneRole::UpperLeg);
    CHECK(animation_x_physics::RoleOf("mixamorig:LeftLeg") == BoneRole::LowerLeg);
    CHECK(animation_x_physics::RoleOf("upperarm_l") == BoneRole::UpperArm);
    CHECK(animation_x_physics::RoleOf("J_Bip_C_Hips", &side) == BoneRole::Pelvis && side == 0);
    CHECK(animation_x_physics::RoleOf("spine_02") == BoneRole::Spine);
    CHECK(animation_x_physics::RoleOf("UpperChest") == BoneRole::Spine);
    CHECK(animation_x_physics::RoleOf("Head") == BoneRole::Head);
    CHECK(animation_x_physics::RoleOf("Neck") == BoneRole::Neck);
    // 指・ねじれの骨・左右の無い腕は役が無い
    CHECK(animation_x_physics::RoleOf("mixamorig:LeftHandIndex1") == BoneRole::None);
    CHECK(animation_x_physics::RoleOf("upperarm_twist_01_l") == BoneRole::None);
    CHECK(animation_x_physics::RoleOf("Arm") == BoneRole::None);
    CHECK(animation_x_physics::RoleOf("mixamorig:LeftShoulder") == BoneRole::None);
}

RM_TEST(Ragdoll_DriveModelPoseMovesTheBoneAndItsChildren) {
    // 3 本の鎖 (上へ 1 ずつ)。真ん中の骨をモデルの空間で X へ 2 ずらして Z のまわりに 90 度回す。
    space3d::Skeleton s;
    for (int i = 0; i < 3; ++i) {
        space3d::Bone b;
        b.name = "b" + std::to_string(i);
        b.parent = i - 1;
        b.rest.t = {0, i == 0 ? 0.f : 1.f, 0};
        s.bones.push_back(b);
    }
    const animation3d::Pose rest = animation3d::RestPose(s);
    const space3d::Mat4 want = space3d::TRSMatrix({{2, 1, 0}, space3d::QuatAxisAngle({0, 0, 1}, 3.14159265f / 2), {1, 1, 1}});
    const int bones[] = {1};
    animation3d::Pose pose = rest;
    std::vector<space3d::Mat4> before;
    animation3d::DriveModelPose(s, bones, std::span<const space3d::Mat4>(&want, 1), 1.f, pose, &before);
    std::vector<space3d::Mat4> model;
    animation3d::ModelMatrices(s, pose, model);
    CHECK(Near(Pos(model[1]).x, 2) && Near(Pos(model[1]).y, 1));
    // 子は置いた骨の向きでついて来る (上の 1 が -X へ)
    CHECK(Near(Pos(model[2]).x, 1) && Near(Pos(model[2]).y, 1));
    // 置く前の行列は休みの姿勢
    CHECK(before.size() == 3 && Near(Pos(before[2]).y, 2) && Near(Pos(before[2]).x, 0));
    // 重み 0.5: 位置は半分
    pose = rest;
    animation3d::DriveModelPose(s, bones, std::span<const space3d::Mat4>(&want, 1), 0.5f, pose);
    animation3d::ModelMatrices(s, pose, model);
    CHECK(Near(Pos(model[1]).x, 1));
    // 重み 0: 何も変えない
    pose = rest;
    animation3d::DriveModelPose(s, bones, std::span<const space3d::Mat4>(&want, 1), 0.f, pose);
    animation3d::ModelMatrices(s, pose, model);
    CHECK(Near(Pos(model[1]).x, 0) && Near(Pos(model[2]).y, 2));
}

RM_TEST(Ragdoll_AutoPartsForAHuman) {
    const auto skin = Mannequin();
    const auto parts = animation_x_physics::AutoParts(*skin, 1.f, 70.f);
    // 腰・背骨 2 つ・頭・腕 3 x 2・脚 3 x 2 = 16
    CHECK(parts.size() == 16);
    float mass = 0;
    bool hasNeck = false, hasFinger = false, hasShoulder = false;
    for (const auto& p : parts) {
        mass += p.mass;
        hasNeck = hasNeck || p.bone == "mixamorig:Neck";
        hasFinger = hasFinger || p.bone.find("Middle") != std::string::npos;
        hasShoulder = hasShoulder || p.bone.find("Shoulder") != std::string::npos;
        CHECK(p.radius > 0.005f && p.radius < 0.3f);
    }
    CHECK(std::fabs(mass - 70.f) < 0.2f);
    CHECK(!hasNeck && !hasFinger && !hasShoulder);
    // 膝は後ろへ・肘は前へだけ曲がる
    for (const auto& p : parts) {
        if (p.bone == "mixamorig:LeftLeg") CHECK(p.bendCenter < 0);
        if (p.bone == "mixamorig:LeftForeArm") CHECK(p.bendCenter > 0);
        if (p.bone == "mixamorig:Spine1") CHECK(false);  // (背骨は一番下と一番上だけ)
    }
    // 体の形: 腰が根、腿の親は腰、頭の親は胸 (Spine2)、上腕の親も胸
    const auto shape = animation_x_physics::BuildShape(*skin, parts, 1.f, "", 70.f);
    CHECK(shape.problems.empty() && shape.parts.size() == 16 && !shape.partial);
    const auto* hips = PartNamed(shape.parts, "mixamorig:Hips");
    const auto* chest = PartNamed(shape.parts, "mixamorig:Spine2");
    const auto* head = PartNamed(shape.parts, "mixamorig:Head");
    const auto* arm = PartNamed(shape.parts, "mixamorig:LeftArm");
    const auto* thigh = PartNamed(shape.parts, "mixamorig:LeftUpLeg");
    const auto* fore = PartNamed(shape.parts, "mixamorig:LeftForeArm");
    CHECK(hips && chest && head && arm && thigh && fore);
    if (hips && chest && head && arm && thigh && fore) {
        CHECK(hips->parent == -1);
        CHECK(&shape.parts[static_cast<size_t>(thigh->parent)] == hips);
        CHECK(&shape.parts[static_cast<size_t>(head->parent)] == chest);
        CHECK(&shape.parts[static_cast<size_t>(arm->parent)] == chest);
        // 腿は下へ (次の体のすねまで 0.45)、上腕は +X へ (前腕まで 0.28)、胸は首まで (頭までではない)
        CHECK(Near(thigh->dir.y, -1) && Near(thigh->length, 0.45f));
        CHECK(Near(arm->dir.x, 1) && Near(arm->length, 0.28f));
        CHECK(Near(chest->length, 0.15f));
        // 曲がる軸: 腿は横 (X)、上腕は上下 (Y)
        CHECK(std::fabs(thigh->bend.x) > 0.99f && std::fabs(arm->bend.y) > 0.99f);
        CHECK(Near(fore->restPosition.x, 0.43f) && Near(fore->restPosition.y, 1.44f));
    }
    // 大きさ 2 倍: 長さも 2 倍
    const auto big = animation_x_physics::BuildShape(*skin, parts, 2.f, "", 70.f);
    const auto* bigThigh = PartNamed(big.parts, "mixamorig:LeftUpLeg");
    CHECK(bigThigh && Near(bigThigh->length, 0.9f));
}

RM_TEST(Ragdoll_AutoPartsForAChain) {
    // 人型でない鎖 (しっぽ): 根と長い骨。
    space3d::SkinData skin;
    for (int i = 0; i < 6; ++i) {
        space3d::Bone b;
        b.name = "Tail" + std::to_string(i);
        b.parent = i - 1;
        b.rest.t = {0, 0, i == 0 ? 0.f : 0.3f};
        skin.skeleton.bones.push_back(b);
    }
    const auto parts = animation_x_physics::AutoParts(skin, 1.f, 10.f);
    CHECK(parts.size() == 5);  // (先の骨は子が無い: 体にしない)
    float mass = 0;
    for (const auto& p : parts) mass += p.mass;
    CHECK(std::fabs(mass - 10.f) < 0.1f);
    // 一覧が空なら BuildShape が自動で作る
    const auto shape = animation_x_physics::BuildShape(skin, {}, 1.f, "", 10.f);
    CHECK(shape.parts.size() == 5 && shape.parts[0].parent == -1 && shape.parts[4].parent == 3);
}

RM_TEST(Ragdoll_BuildShapeProblemsAndPartial) {
    const auto skin = Mannequin();
    auto parts = animation_x_physics::AutoParts(*skin, 1.f, 70.f);
    animation_x_physics::RagdollPart missing;
    missing.bone = "NoSuchBone";
    parts.push_back(missing);
    parts.push_back(parts.front());  // (同じ骨の 2 つ目)
    const auto shape = animation_x_physics::BuildShape(*skin, parts, 1.f, "", 70.f);
    CHECK(shape.parts.size() == 16 && shape.problems.size() == 2);
    // 左腕から下だけ: 上の端 (胸・動かない) + 上腕・前腕・手
    parts.resize(16);
    const auto arm = animation_x_physics::BuildShape(*skin, parts, 1.f, "mixamorig:LeftShoulder", 70.f);
    CHECK(arm.partial && arm.parts.size() == 4);
    if (arm.parts.size() == 4) {
        CHECK(arm.parts[0].name == "mixamorig:Spine2" && arm.parts[0].kinematic && !arm.parts[0].driven && arm.parts[0].parent == -1);
        CHECK(arm.parts[1].name == "mixamorig:LeftArm" && arm.parts[1].parent == 0 && !arm.parts[1].kinematic);
        CHECK(arm.parts[3].name == "mixamorig:LeftHand" && arm.parts[3].parent == 2);
    }
    // 無い骨・下に体が無い骨: 全身のまま (知らせる)
    const auto none = animation_x_physics::BuildShape(*skin, parts, 1.f, "Nope", 70.f);
    CHECK(!none.partial && none.parts.size() == 16 && none.problems.size() == 1);
    const auto leaf = animation_x_physics::BuildShape(*skin, parts, 1.f, "mixamorig:HeadTop_End", 70.f);
    CHECK(!leaf.partial && leaf.parts.size() == 16 && leaf.problems.size() == 1);
}

RM_TEST(Ragdoll_FallsAndGoesBackToTheAnimation) {
    World w;
    Setup(w, false);
    Scene& s = w.scene;
    w.Run(20);  // (立つ。アニメーションの姿勢ができる)
    CHECK(!animation_x_physics::RagdollActive(s, w.hero));
    CHECK(Find<physics::Character>(s, w.hero) != nullptr);
    CHECK(animation_x_physics::EnableRagdoll(s, w.hero, true));
    CHECK(animation_x_physics::AddRagdollImpulse(s, w.hero, "mixamorig:Head", {0, 0, 3}));  // (少し前へ: いつも同じ倒れ方)
    w.Run(2);
    CHECK(animation_x_physics::RagdollActive(s, w.hero));
    CHECK(animation_x_physics::RagdollBodies(s, w.hero) == 16);
    // 全身: キャラクターを預かる (部品が無い)・アニメーターに体の姿勢 (全身)
    CHECK(Find<physics::Character>(s, w.hero) == nullptr);
    CHECK(RunOf(w).drive.Active() && RunOf(w).drive.full && RunOf(w).drive.bones.size() == 16);
    const auto headAt = animation_x_physics::RagdollBonePosition(s, w.hero, "mixamorig:Head");
    CHECK(headAt && headAt->y > 1.4f);
    // 光線がラグドールの体に当たると、その物 (キャラクターは預かっている)
    const auto hit = physics::FindWorldOf(s)->Raycast({0, 1.3f, 2}, {0, 0, -1}, 5);
    CHECK(hit && hit->entity == w.hero);
    w.Run(240);  // 4 秒: 倒れて止まる
    const auto headDown = animation_x_physics::RagdollBonePosition(s, w.hero, "mixamorig:Head");
    CHECK(headDown && headDown->y < 0.6f);
    CHECK(animation_x_physics::RagdollResting(s, w.hero).value_or(false));
    // 物の位置は腰の下の地面へ (床の上 = 0)
    const auto& t = *Find<space3d::Transform>(s, w.hero);
    const auto hips = animation_x_physics::RagdollBonePosition(s, w.hero, "mixamorig:Hips");
    CHECK(hips && Near(t.position.x, hips->x, 0.05f) && Near(t.position.z, hips->z, 0.05f) && std::fabs(t.position.y) < 0.05f);
    // アニメーターの骨の行列 (モデルの空間 → ワールド) が体の所にある
    const space3d::Mat4* head = game_x_animation::BoneModelMatrix(RunOf(w), "mixamorig:Head");
    CHECK(head && headDown);
    if (head && headDown) {
        const Vec3 at = space3d::TransformPoint(space3d::LocalMatrix(t), Pos(*head));
        CHECK(space3d::Length({at.x - headDown->x, at.y - headDown->y, at.z - headDown->z}) < 0.02f);
    }
    // 外す: 体は消え、キャラクターが戻り、0.4 秒でアニメーションへ
    CHECK(animation_x_physics::EnableRagdoll(s, w.hero, false));
    w.Run(1);
    CHECK(!animation_x_physics::RagdollActive(s, w.hero));
    CHECK(Find<physics::Character>(s, w.hero) != nullptr);
    CHECK(RunOf(w).drive.Active() && RunOf(w).drive.weight < 1.f);
    w.Run(30);
    CHECK(!RunOf(w).drive.Active());
    const space3d::Mat4* standing = game_x_animation::BoneModelMatrix(RunOf(w), "mixamorig:Head");
    CHECK(standing && Near(Pos(*standing).y, 1.59f, 0.01f));
    CHECK(physics::FindWorldOf(s)->Characters() == 1);
}

RM_TEST(Ragdoll_ImpulseBeforeTheBodiesAndFromTheStart) {
    World w;
    Setup(w, true);  // 始めから
    Scene& s = w.scene;
    // 体ができる前の力積は、できたときに押す
    CHECK(animation_x_physics::AddRagdollImpulse(s, w.hero, "mixamorig:Head", {0, 0, -40}));
    w.Run(3);
    CHECK(animation_x_physics::RagdollActive(s, w.hero));
    w.Run(60);
    const auto head = animation_x_physics::RagdollBonePosition(s, w.hero, "mixamorig:Head");
    CHECK(head && head->z < -0.3f);  // 後ろへ倒れた
    CHECK(animation_x_physics::RagdollFaceUp(s, w.hero).value_or(false));  // 仰向け
    // 無い骨の体は押せない
    CHECK(!animation_x_physics::AddRagdollImpulse(s, w.hero, "Nope", {0, 1, 0}));
}

RM_TEST(Ragdoll_ArmOnlyAndPowered) {
    // 左腕から下だけ: キャラクターは残る・腕は垂れる。姿勢を追うと T のまま。
    for (const bool powered : {false, true}) {
        World w;
        Setup(w, true);
        Scene& s = w.scene;
        auto& rd = *Find<animation_x_physics::Ragdoll>(s, w.hero);
        rd.fromBone = "mixamorig:LeftShoulder";
        if (powered) {
            rd.motion = animation_x_physics::RagdollMotion::Powered;
            rd.strength = 1;
        }
        w.Run(90);
        CHECK(animation_x_physics::RagdollBodies(s, w.hero) == 4);
        CHECK(Find<physics::Character>(s, w.hero) != nullptr);
        CHECK(RunOf(w).drive.Active() && !RunOf(w).drive.full && RunOf(w).drive.bones.size() == 3);
        const auto hand = animation_x_physics::RagdollBonePosition(s, w.hero, "mixamorig:LeftHand");
        const auto& t = *Find<space3d::Transform>(s, w.hero);
        CHECK(hand.has_value());
        if (!hand) continue;
        const float handHigh = hand->y - t.position.y;  // (T の形の手は 1.44)
        if (powered) {
            CHECK(handHigh > 1.3f);
        } else {
            CHECK(handHigh < 1.2f);
        }
    }
}

RM_TEST(Ragdoll_PhysicsWorldGoneFirst) {
    // Play の終わりに物理のワールドが先に消えても、ラグドールが後で片付けても崩れない (OnClose)。
    World w;
    Setup(w, true);
    w.Run(5);
    CHECK(animation_x_physics::RagdollActive(w.scene, w.hero));
    w.scene.PlayStatesOf().Slot("rm_engine.physics.world").reset();
    CHECK(!animation_x_physics::RagdollActive(w.scene, w.hero));
    w.Run(2);  // (新しい物理のワールドで作り直す)
    CHECK(animation_x_physics::RagdollActive(w.scene, w.hero));
    // 部品を外すと片付けて、預かった部品を返す
    auto& comps = w.scene.Find(w.hero)->components;
    std::erase_if(comps, [](const game_production::Component& c) { return c.type == reflect::TypeOf<animation_x_physics::Ragdoll>().name; });
    w.Run(1);
    CHECK(!animation_x_physics::RagdollActive(w.scene, w.hero));
    CHECK(Find<physics::Character>(w.scene, w.hero) != nullptr);
}

// 当たる相手を選ぶ (physics の CollisionLayers.h): 体は物のレイヤー。床と当たらないレイヤーに変えると、倒れている体も落ちる。
RM_TEST(Ragdoll_BodiesFollowTheCollisionLayer) {
    World w;
    Setup(w, true);
    physics::CollisionLayers layers;
    physics::SetLayersApart(layers, "Ghost", "", true);
    physics::WorldOf(w.scene).SetLayers({"Ghost"}, layers);
    w.Run(120);
    const float rest = Find<space3d::Transform>(w.scene, w.hero)->position.y;
    CHECK(rest > -0.5f);
    w.scene.Find(w.hero)->data.layer = "Ghost";
    w.Run(60);
    CHECK(Find<space3d::Transform>(w.scene, w.hero)->position.y < rest - 2.f);
}
