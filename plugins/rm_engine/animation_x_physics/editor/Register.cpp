#include "rm_engine/animation_x_physics/editor/Register.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/animation_x_physics/runtime/Ragdoll.h"
#include "rm_engine/animation_x_physics/runtime/RagdollShape.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_x_3d/editor/PoseLines.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_animation/editor/Connector.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rm::animation_x_physics {

namespace {

namespace theme = editor::theme;
using editor::Tr;
using game_production::DebugDraw;
using game_production::DebugSpace;
using game_production::Scene;
using game_production::SceneEntity;
using space3d::Mat4;

template <class T>
size_t FieldOf(std::string_view name) {
    const auto fields = reflect::TypeOf<T>().fields;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (std::string_view(fields[i].name) == name) return i;
    }
    return fields.size();
}

template <class T>
const T* ComponentOn(const SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

// 物の大きさ (行列の 3 つの軸の長さの平均)。ランタイム (RagdollWorld.cpp) と同じ求め方: 体の一覧の m はこれを掛けたもの。
float ScaleOf(const Mat4& m) {
    float sum = 0;
    for (int c = 0; c < 3; ++c) sum += std::sqrt(m.m[c][0] * m.m[c][0] + m.m[c][1] * m.m[c][1] + m.m[c][2] * m.m[c][2]);
    return sum > 1e-6f ? sum / 3.f : 1.f;
}

// --- 骨の欄: 同じ物のモデルの骨の木 -------------------------------------------------------------
std::optional<std::vector<editor::inspector::Choice>> BoneChoices(editor::SoftwareHost& host, const Scene& scene, int entity,
                                                                  const reflect::FieldPath& path) {
    const bool partBone = path.size() == 3 && path[0] == FieldOf<Ragdoll>("parts") && path[2] == FieldOf<RagdollPart>("bone");
    const bool from = path.size() == 1 && path[0] == FieldOf<Ragdoll>("fromBone");
    if (!partBone && !from) return std::nullopt;
    const std::vector<game_x_animation::BoneRow> tree = game_x_animation::ModelBoneTree(host, scene, entity);
    if (tree.empty()) return std::nullopt;  // (モデルが無い・読めない: 名前を打てる文字の欄)
    std::vector<editor::inspector::Choice> out;
    out.push_back({"", from ? Tr(L"(全身)") : Tr(L"(選んでいない)")});
    for (const game_x_animation::BoneRow& b : tree) out.push_back({b.name, game_x_animation::BoneTreeLabel(b)});
    return out;
}

// --- 「直す」: 骨から作る / 一覧を空にする ---------------------------------------------------------
AssetRef ModelOn(const SceneEntity& e) {
    const game_x_3d::MeshRenderer* mr = ComponentOn<game_x_3d::MeshRenderer>(e);
    return mr && mr->shape == game_x_3d::MeshShape::Model ? mr->model : AssetRef{};
}

std::vector<editor::w::Action> RagdollFixes(const game_production::ComponentFixHost& fh, const Scene& scene, int entity) {
    std::vector<editor::w::Action> out;
    const SceneEntity* e = scene.Find(entity);
    const Ragdoll* rd = e ? ComponentOn<Ragdoll>(*e) : nullptr;
    if (!fh.host || !rd) return out;
    const AssetRef model = ModelOn(*e);
    const float scale = ScaleOf(game_x_3d::WorldMatrixOf(scene, entity));
    auto edit = fh.edit;
    editor::SoftwareHost* host = fh.host;
    editor::w::Action make;
    make.label = rd->parts.empty() ? Tr(L"骨から作る") : Tr(L"骨から作り直す (一覧を置き換える)");
    make.enabled = !model.Empty();
    make.run = [edit, host, model, scale, entity] {
        // (押したときに読む: 一覧を描くたびには読まない)
        std::string err;
        const auto mesh = space3d::LoadMeshFile(host->AssetFile(model), &err);
        if (!mesh || !mesh->skin) {
            if (mesh) log::Warn("ラグドール: モデルに骨がありません (骨から作れません)");
            else log::Warn("ラグドール: モデルを読めません: {}", err);
            return;
        }
        auto skin = mesh->skin;
        edit("ラグドールの体を骨から作る", [skin, scale, entity](Scene& s) {
            SceneEntity* target = s.Find(entity);
            game_production::Component* c = target ? target->FindComponent(reflect::TypeOf<Ragdoll>().name) : nullptr;
            if (!c || !c->Known()) return;
            Ragdoll& r = *static_cast<Ragdoll*>(c->value.Get());
            r.parts = AutoParts(*skin, scale, r.totalMass);
        });
    };
    out.push_back(std::move(make));
    if (!rd->parts.empty()) {
        editor::w::Action clear;
        clear.label = Tr(L"一覧を空にする (Play で骨から自動に作る)");
        clear.run = [edit, entity] {
            edit("ラグドールの体の一覧を空にする", [entity](Scene& s) {
                SceneEntity* target = s.Find(entity);
                game_production::Component* c = target ? target->FindComponent(reflect::TypeOf<Ragdoll>().name) : nullptr;
                if (c && c->Known()) static_cast<Ragdoll*>(c->value.Get())->parts.clear();
            });
        };
        out.push_back(std::move(clear));
    }
    return out;
}
std::wstring RagdollFixLabel() { return Tr(L"体の一覧"); }

// --- シーンビューの線: 体のカプセルと関節 (今の姿勢の骨の場所で) ----------------------------------
void Segment(DebugDraw& out, Vec3 a, Vec3 b, Color c) { out.Add(DebugSpace::Space3D, a, b, c, 0); }

// a から b へのカプセル (半径 r) の線: 両端の輪・4 本の縦の線・両端の半球の弧 2 本ずつ。
void CapsuleLines(DebugDraw& out, Vec3 a, Vec3 b, float r, Color col) {
    using space3d::operator+;
    using space3d::operator-;
    using space3d::operator*;
    Vec3 axis = space3d::Normalize(b - a);
    if (space3d::Length(axis) < 0.5f) axis = {0, 1, 0};
    const Vec3 helper = std::fabs(axis.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    const Vec3 u = space3d::Normalize(space3d::Cross(axis, helper));
    const Vec3 v = space3d::Cross(axis, u);
    constexpr int kSides = 16;
    const float step = 2 * std::numbers::pi_v<float> / kSides;
    for (int i = 0; i < kSides; ++i) {
        const float t0 = step * static_cast<float>(i), t1 = step * static_cast<float>(i + 1);
        const Vec3 p0 = u * (std::cos(t0) * r) + v * (std::sin(t0) * r);
        const Vec3 p1 = u * (std::cos(t1) * r) + v * (std::sin(t1) * r);
        Segment(out, a + p0, a + p1, col);
        Segment(out, b + p0, b + p1, col);
    }
    for (const Vec3 side : {u, v}) {
        Segment(out, a + side * r, b + side * r, col);
        Segment(out, a - side * r, b - side * r, col);
        // 半球の弧 (半分の円): 端から外へ。
        for (int i = 0; i < kSides / 2; ++i) {
            const float t0 = step * static_cast<float>(i), t1 = step * static_cast<float>(i + 1);
            Segment(out, b + side * (std::cos(t0) * r) + axis * (std::sin(t0) * r), b + side * (std::cos(t1) * r) + axis * (std::sin(t1) * r), col);
            Segment(out, a + side * (std::cos(t0) * r) - axis * (std::sin(t0) * r), a + side * (std::cos(t1) * r) - axis * (std::sin(t1) * r), col);
        }
    }
}

void RagdollLines(const Scene& scene, const game_x_3d::PosedModel& m, DebugDraw& out) {
    using space3d::operator+;
    using space3d::operator*;
    const SceneEntity* e = scene.Find(m.entity);
    const Ragdoll* rd = e ? ComponentOn<Ragdoll>(*e) : nullptr;
    if (!rd || !m.skin || m.bones.size() != m.skin->skeleton.bones.size()) return;
    const float scale = ScaleOf(game_x_3d::WorldMatrixOf(scene, m.entity));
    const RagdollShapeResult shape = BuildShape(*m.skin, rd->parts, scale, rd->fromBone, rd->totalMass);
    const Color body = theme::SceneCollider(), anchor = theme::SceneColliderInactive(), joint = theme::SceneMark();
    std::vector<Vec3> starts(shape.parts.size());
    for (size_t k = 0; k < shape.parts.size(); ++k) {
        const PartShape& p = shape.parts[k];
        if (p.bone < 0 || static_cast<size_t>(p.bone) >= m.bones.size()) continue;
        const Mat4& bm = m.bones[static_cast<size_t>(p.bone)];
        const Vec3 a{bm.m[3][0], bm.m[3][1], bm.m[3][2]};
        const Vec3 dir = space3d::Normalize(space3d::TransformDirection(bm, p.dir));
        starts[k] = a;
        // (カプセルは骨の位置から dir へ length。半径の分だけ内へ: 端の丸みが骨の先に届く)
        const float inner = std::max(0.f, p.length - 2 * p.radius);
        const Vec3 from = a + dir * ((p.length - inner) * 0.5f);
        CapsuleLines(out, from, from + dir * inner, p.radius, p.kinematic ? anchor : body);
    }
    // 関節: 子の体の始め (骨の位置) に小さな十字と、親の体の始めへの線。
    for (size_t k = 0; k < shape.parts.size(); ++k) {
        const int parent = shape.parts[k].parent;
        if (parent < 0) continue;
        const Vec3 at = starts[k];
        const float s = 0.03f * scale;
        Segment(out, at + Vec3{-s, 0, 0}, at + Vec3{s, 0, 0}, joint);
        Segment(out, at + Vec3{0, -s, 0}, at + Vec3{0, s, 0}, joint);
        Segment(out, at + Vec3{0, 0, -s}, at + Vec3{0, 0, s}, joint);
        Segment(out, starts[static_cast<size_t>(parent)], at, joint);
    }
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_production::ComponentLook kLook{
        .type = &reflect::TypeOf<Ragdoll>, .choices = &BoneChoices, .fixes = &RagdollFixes, .fixLabel = &RagdollFixLabel};
    registry.Contribute(game_production::kComponentLookPoint, kLook);
    static const game_x_3d::PoseLinesInfo kPoseLines{&RagdollLines};
    registry.Contribute(game_x_3d::kPoseLinesPoint, kPoseLines);
}

}  // namespace rm::animation_x_physics
