#include "rm_engine/game_x_mesh_edit/editor/Register.h"

#include "base/FileName.h"
#include "base/Log.h"
#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_mesh_edit/runtime/SliceScene.h"
#include "rm_engine/game_x_mesh_edit/runtime/Sliceable.h"
#include "rm_engine/mesh_edit/runtime/GlbWrite.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace rm::game_x_mesh_edit {

namespace {

namespace theme = editor::theme;
using editor::Tr;
using game_production::Component;
using game_production::DebugDraw;
using game_production::DebugSpace;
using game_production::Scene;
using game_production::SceneEntity;
using space3d::operator+;
using space3d::operator-;
using space3d::operator*;

template <class T>
T* Part(Scene& scene, int id) {
    SceneEntity* e = scene.Find(id);
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}
template <class T>
const T* Part(const Scene& scene, int id) {
    const SceneEntity* e = scene.Find(id);
    const Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

// --- シーンビューの線: 刃の面 ------------------------------------------------------------------------
// 刃の線 (両端は線の長さまで) を、奥行きの両端と真ん中に描き、点ごとに奥行きの向きの線でつなぐ。表の向きに矢印。
void BladeLines(const Scene& scene, std::span<const int> selection, bool all, DebugDraw& out) {
    if (!all && selection.empty()) return;
    const std::string type = reflect::TypeOf<SliceBlade>().name;
    for (const SceneEntity& e : scene.Entities()) {
        const int id = e.data.id;
        if (!all && std::find(selection.begin(), selection.end(), id) == selection.end()) continue;
        const Component* c = e.FindComponent(type);
        if (!c || !c->Known()) continue;
        const SliceBlade& blade = *static_cast<const SliceBlade*>(c->value.Get());
        const WorldBlade wb = BladeOfEntity(scene, id, blade);
        const Vec3 u = wb.blade.across, v = wb.blade.normal, w = space3d::Cross(u, v);
        const float half = std::max(wb.depth, 0.0f) > 0 ? wb.depth : std::max(blade.blade.length * 0.5f, 0.5f);
        const Color edge = theme::SceneBrush(), front = theme::SceneCollider();
        auto at = [&](Vec2 p, float z) { return wb.blade.origin + u * p.x + v * p.y + w * z; };
        const std::vector<Vec2>& line = wb.blade.line;
        for (size_t i = 0; i < line.size(); ++i) {
            if (i + 1 < line.size()) {
                for (const float z : {-half, 0.0f, half}) out.Add(DebugSpace::Space3D, at(line[i], z), at(line[i + 1], z), edge, 0);
            }
            if (i == 0 || i + 1 == line.size() || line.size() <= 8 || i % (line.size() / 8) == 0) {
                out.Add(DebugSpace::Space3D, at(line[i], -half), at(line[i], half), edge, 0);
            }
        }
        // 表の向き (真ん中から、線の長さの 1/4 の矢印)。
        const float len = std::max(blade.blade.length * 0.25f, 0.1f);
        const Vec3 base = wb.blade.origin, tip = base + v * len;
        out.Add(DebugSpace::Space3D, base, tip, front, 0);
        out.Add(DebugSpace::Space3D, tip, tip - v * (len * 0.3f) + u * (len * 0.15f), front, 0);
        out.Add(DebugSpace::Space3D, tip, tip - v * (len * 0.3f) - u * (len * 0.15f), front, 0);
    }
}

// --- 試し斬り ------------------------------------------------------------------------------------------
// かけらを書く .glb の場所 (Assets/Sliced/<名前>_<番号>.glb。前からあるファイルは上書きしない)。空: 作れない。
std::filesystem::path PieceFile(editor::SoftwareHost& host, const std::string& name) {
    namespace fs = std::filesystem;
    const fs::path dir = host.GetProject().AssetsDir() / L"Sliced";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string base = ValidateFileName(name, 40) == FileNameError::None ? name : editor::TrU8("かけら");
    for (int n = 1; n < 10000; ++n) {
        const fs::path file = dir / PathFromUtf8(std::format("{}_{}.glb", base, n));
        if (!fs::exists(file, ec)) return file;
    }
    return {};
}

// 刃 `bladeEntity` の面に入るメッシュの物を斬る (斬る物があればそれだけ)。`scene` は Undo の中で変える。斬れた数。
int CutInEditor(editor::SoftwareHost& host, Scene& scene, int bladeEntity) {
    const SliceBlade* found = Part<SliceBlade>(scene, bladeEntity);
    if (!found) return 0;
    const SliceBlade blade = *found;
    const WorldBlade wb = BladeOfEntity(scene, bladeEntity, blade);
    const std::string meshType = reflect::TypeOf<game_x_3d::MeshRenderer>().name;
    std::vector<int> targets;
    if (!blade.target.Empty()) {
        targets.push_back(static_cast<int>(blade.target.id));
    } else {
        for (const SceneEntity& e : scene.Entities()) {
            if (e.data.id != bladeEntity && e.FindComponent(meshType)) targets.push_back(e.data.id);
        }
    }
    // 部品の型 (スクリプトでない物): 「スクリプトも写す」が切れた「斬れる」の物の、新しいかけらに残す。
    std::unordered_set<std::string> components;
    for (const auto& c : host.Registry().Contributions<game_production::ComponentInfo>(game_production::kComponentPoint)) {
        components.insert(std::string(c.item->type().name));
    }
    auto models = [&host](const AssetRef& ref) -> std::optional<space3d::MeshData> {
        std::string err;
        auto mesh = space3d::LoadMeshFile(host.AssetFile(ref), &err);
        if (!mesh) log::Warn("試し斬り: モデルを読めません: {}", err);
        return mesh;
    };
    int count = 0;
    for (const int id : targets) {
        std::string why;
        auto source = SourceOf(scene, id, models, &why);
        const SceneEntity* e = scene.Find(id);
        const std::string name = e ? e->data.name : std::string();
        if (!source) {
            if (!blade.target.Empty()) log::Warn("試し斬り: {} は斬れません: {}", name, why);
            continue;
        }
        const space3d::Mat4 world = game_x_3d::WorldMatrixOf(scene, id);
        if (!BladeTouches(wb, world, source->mesh.min, source->mesh.max)) continue;
        const Sliceable* sl = Part<Sliceable>(scene, id);
        const Sliceable settings = sl ? *sl : Sliceable{};
        auto pieces = CutSource(*source, world, wb.blade, settings.cutTile);
        if (!pieces) continue;
        const float frontVolume = pieces->frontVolume, backVolume = pieces->backVolume;
        const int cap = pieces->capMaterial;
        // 絵がモデルの隣のファイルのとき (モデルのフォルダからの相対)。
        const std::filesystem::path modelDir = source->model.Empty() ? std::filesystem::path() : host.AssetFile(source->model).parent_path();
        mesh_edit::ImageBytes images = [modelDir](const space3d::MeshImage& image) -> std::optional<std::vector<uint8_t>> {
            if (modelDir.empty() || image.file.empty()) return std::nullopt;
            std::string err;
            const auto bytes = platform::ReadFileBytes(modelDir / PathFromUtf8(image.file), &err);
            if (!bytes) return std::nullopt;
            return std::vector<uint8_t>(bytes->begin(), bytes->end());
        };
        bool written = true;
        auto place = [&](Scene& s, int pieceId, space3d::MeshData mesh, bool) {
            auto* mr = Part<game_x_3d::MeshRenderer>(s, pieceId);
            if (!mr) return;
            const std::filesystem::path file = PieceFile(host, name);
            std::string err;
            if (file.empty() || !platform::WriteFileAtomic(file, mesh_edit::WriteGlb(mesh, images), &err)) {
                log::Error("試し斬り: かけらのファイルを書けません ({}): {}", PathToUtf8(file), err);
                written = false;
                return;
            }
            const AssetRef ref = host.AssetOf(file);
            if (ref.Empty()) {
                log::Warn("試し斬り: かけらを書きましたが、アセットとして読めません: {}", PathToUtf8(file));
                written = false;
                return;
            }
            mr->shape = game_x_3d::MeshShape::Model;
            mr->model = ref;
            mr->made = 0;
            if (cap >= 0) {
                const AssetRef look = !settings.cutMaterial.Empty() ? settings.cutMaterial : (!mr->materials.empty() ? mr->materials[0] : AssetRef{});
                if (!look.Empty()) {
                    if (mr->materials.size() <= static_cast<size_t>(cap)) mr->materials.resize(static_cast<size_t>(cap) + 1);
                    if (mr->materials[static_cast<size_t>(cap)].Empty()) mr->materials[static_cast<size_t>(cap)] = look;
                }
            }
        };
        auto keep = [&](std::string_view type) { return !sl || settings.copyScripts || components.contains(std::string(type)); };
        const SplitResult r = SplitEntity(scene, id, std::move(*pieces), wb.blade, keep, place);
        if (r.front == 0) continue;
        ++count;
        // 当たりと重さ (Play の中の斬ると同じ: コライダーはメッシュに、重さは体積で分ける)。
        const float total = frontVolume + backVolume;
        for (const int pieceId : {r.front, r.back}) {
            if (auto* c = Part<physics::Collider>(scene, pieceId)) c->shape = physics::Shape::Mesh;
            if (auto* body = Part<physics::Rigidbody>(scene, pieceId)) {
                const float share = total > 1e-9f ? (pieceId == r.front ? frontVolume : backVolume) / total : 0.5f;
                body->mass = std::max(0.001f, body->mass * share);
            }
        }
        if (written) log::Info("試し斬り: {} を 2 つに斬りました (かけらは Assets/Sliced/)", name);
    }
    if (count == 0) log::Info("試し斬り: 刃の面に入る物がありません");
    return count;
}

// 刃を置く: その物の真ん中に、物の大きさを覆う刃 (横向きの面) を作る。
int PlaceBlade(Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    if (!e) return 0;
    const space3d::Mat4 world = game_x_3d::WorldMatrixOf(scene, entity);
    const space3d::WorldPlacement place = space3d::Decompose(world);
    const float size = std::max({place.scale.x, place.scale.y, place.scale.z, 0.1f}) * 1.5f;
    const int id = scene.Create(editor::TrU8("刃"), e->data.parent);
    scene.AddComponent(id, reflect::TypeOf<space3d::Transform>());
    scene.AddComponent(id, reflect::TypeOf<SliceBlade>());
    if (auto* t = Part<space3d::Transform>(scene, id)) {
        const space3d::Mat4 parent = game_x_3d::WorldMatrixOf(scene, id, false);
        space3d::WorldPlacement want;
        want.position = place.position;
        *t = space3d::FromWorld(*t, parent, want);
    }
    if (auto* b = Part<SliceBlade>(scene, id)) {
        b->blade.length = size;
        b->depth = size;
        b->target.id = static_cast<uint64_t>(entity);
    }
    return id;
}

std::vector<editor::w::Action> BladeFixes(const game_production::ComponentFixHost& fh, const Scene& scene, int entity) {
    std::vector<editor::w::Action> out;
    if (!fh.host || !Part<SliceBlade>(scene, entity)) return out;
    auto edit = fh.edit;
    editor::SoftwareHost* host = fh.host;
    editor::w::Action cut;
    cut.label = Tr(L"斬る");
    cut.run = [edit, host, entity] { edit("試し斬り", [host, entity](Scene& s) { CutInEditor(*host, s, entity); }); };
    out.push_back(std::move(cut));
    return out;
}

std::vector<editor::w::Action> SliceableFixes(const game_production::ComponentFixHost& fh, const Scene& scene, int entity) {
    std::vector<editor::w::Action> out;
    if (!fh.host || !Part<Sliceable>(scene, entity)) return out;
    auto edit = fh.edit;
    editor::w::Action place;
    place.label = Tr(L"刃を置く");
    place.run = [edit, entity] { edit("刃を置く", [entity](Scene& s) { PlaceBlade(s, entity); }); };
    out.push_back(std::move(place));
    return out;
}

std::wstring TryLabel() { return Tr(L"試し斬り"); }

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_production::SceneLinesInfo kLines{&BladeLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    static const game_production::ComponentLook kBladeLook{.type = &reflect::TypeOf<SliceBlade>, .fixes = &BladeFixes, .fixLabel = &TryLabel};
    registry.Contribute(game_production::kComponentLookPoint, kBladeLook);
    static const game_production::ComponentLook kSliceableLook{.type = &reflect::TypeOf<Sliceable>, .fixes = &SliceableFixes, .fixLabel = &TryLabel};
    registry.Contribute(game_production::kComponentLookPoint, kSliceableLook);
}

}  // namespace rm::game_x_mesh_edit
