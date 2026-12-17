#include "rm_engine/game_x_animation/editor/Connector.h"

#include "base/Utf.h"
#include "core/asset/ImportSettings.h"
#include "editor/lang/Lang.h"
#include "editor/help/HelpPage.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "core/reflect/FieldCommand.h"
#include "rm_engine/game_x_animation/editor/TabPreview.h"
#include "rm_engine/game_x_animation/runtime/AnimatorRun.h"
#include "rm_engine/game_x_animation_tab/editor/TabProvider.h"
#include "rm_engine/game_x_3d/editor/PoseLines.h"
#include "rm_engine/game_x_3d/editor/SceneOverlay.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_animation/runtime/Animator.h"
#include "rm_engine/game_x_animation/runtime/AnimatorPoser.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::game_x_animation {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using editor::Tr;
using editor::TrF;

// --- クリップの欄・骨の欄の選択肢 ------------------------------------------------------
// モデルのファイルごとに、クリップの名前と長さ・骨の名前を 1 度読んで覚える (1 秒ごとに、ファイルか .meta が変わったかを
// 見て、変わったら読み直す)。
struct ClipList {
    std::filesystem::path file;
    std::filesystem::file_time_type time{};
    std::chrono::steady_clock::time_point checked{};
    bool looked = false;  // 1 度は探した
    bool ok = false;      // ... そして読めた
    std::vector<std::pair<std::string, float>> clips;  // 名前と長さ (秒)
    std::vector<std::string> bones;                    // 骨の名前 (親が先)
    std::vector<int> parents;                          // bones と同じ並び: 親の番号 (bones の。-1: 根)
};

const ClipList* ClipsOf(editor::SoftwareHost& host, const AssetRef& ref) {
    static std::unordered_map<std::string, ClipList> lists;  // アセット id ごと
    if (ref.Empty()) return nullptr;
    ClipList& l = lists[ref.guid];
    const auto now = std::chrono::steady_clock::now();
    if (l.looked && now - l.checked < std::chrono::seconds(1)) return l.ok ? &l : nullptr;
    l.checked = now;
    const std::filesystem::path file = host.AssetFile(ref);
    std::error_code ec;
    const auto time = file.empty() ? std::filesystem::file_time_type{} : asset::ChangedAt(file, ec);
    if (file.empty() || ec) {
        l.looked = true;
        l.ok = false;
        return nullptr;
    }
    if (l.looked && file == l.file && time == l.time) return l.ok ? &l : nullptr;
    l.looked = true;
    l.file = file;
    l.time = time;
    l.clips.clear();
    l.bones.clear();
    l.parents.clear();
    std::string err;  // (読めないことはシーンビューがコンソールに出す)
    const auto mesh = space3d::LoadMeshFile(file, &err);
    l.ok = mesh.has_value();
    if (mesh) {
        for (const space3d::Clip& c : mesh->clips) l.clips.emplace_back(c.name, c.duration);
        if (mesh->skin) {
            // (「(骨の外)」は出さない。番号は詰めた並びで引き直す)
            const auto& bones = mesh->skin->skeleton.bones;
            std::vector<int> at(bones.size(), -1);
            for (size_t i = 0; i < bones.size(); ++i) {
                if (bones[i].name == space3d::kStaticBoneName) continue;
                at[i] = static_cast<int>(l.bones.size());
                l.bones.push_back(bones[i].name);
                const int p = bones[i].parent;
                l.parents.push_back(p >= 0 && static_cast<size_t>(p) < i ? at[static_cast<size_t>(p)] : -1);
            }
        }
    }
    return l.ok ? &l : nullptr;
}

template <class T>
size_t FieldOf(std::string_view name) {
    const auto fields = reflect::TypeOf<T>().fields;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (std::string_view(fields[i].name) == name) return i;
    }
    return fields.size();
}

// エンティティの「メッシュ (3D モデル)」のモデル (形がモデルのとき。無ければ空)。
AssetRef ModelOn(const game_production::SceneEntity& e) {
    const game_production::Component* mc = e.FindComponent(reflect::TypeOf<game_x_3d::MeshRenderer>().name);
    if (!mc || !mc->Known()) return {};
    const auto& mr = *static_cast<const game_x_3d::MeshRenderer*>(mc->value.Get());
    return mr.shape == game_x_3d::MeshShape::Model ? mr.model : AssetRef{};
}

// アニメーターのクリップの欄: 同じエンティティの「メッシュ (3D モデル)」のモデルのクリップ。モデルが無い・
// 読めないときは、ふつうの文字の欄 (名前を打てる)。
std::optional<std::vector<editor::inspector::Choice>> ClipChoices(editor::SoftwareHost& host, const game_production::Scene& scene, int entity,
                                                                  const reflect::FieldPath& path) {
    // パラメーターの送り手の「入れるもの」: 入っているプラグインが差し出した値 (口 param_feed)。
    if (path.size() == 3 && path[0] == FieldOf<Animator>("feeds") && path[2] == FieldOf<ParamFeed>("source")) {
        std::vector<editor::inspector::Choice> out;
        out.push_back({"", Tr(L"(なし)")});
        for (const auto& f : host.Registry().Contributions<ParamFeedInfo>(kParamFeedPoint)) out.push_back({f.item->id, Utf8ToWide(editor::TrU8(f.item->label))});
        return out;
    }
    if (path.size() != 1 || path[0] != FieldOf<Animator>("clip")) return std::nullopt;
    const game_production::SceneEntity* e = scene.Find(entity);
    const ClipList* list = e ? ClipsOf(host, ModelOn(*e)) : nullptr;
    if (!list) return std::nullopt;
    std::vector<editor::inspector::Choice> out;
    out.push_back({"", Tr(L"(最初のクリップ)")});
    for (const auto& [name, seconds] : list->clips) out.push_back({name, TrF(L"{} ({:.1f} 秒)", Utf8ToWide(name), seconds)});
    return out;
}

// 骨に付ける の骨の欄: アニメーターを持つ一番近い祖先の、メッシュのモデルの骨。見つからない・読めないときは、
// ふつうの文字の欄 (名前を打てる)。
std::optional<std::vector<editor::inspector::Choice>> BoneChoices(editor::SoftwareHost& host, const game_production::Scene& scene, int entity,
                                                                  const reflect::FieldPath& path) {
    if (path.size() != 1 || path[0] != FieldOf<BoneAttach>("bone")) return std::nullopt;
    const game_production::SceneEntity* e = scene.Find(entity);
    const std::string animator = reflect::TypeOf<Animator>().name;
    size_t steps = 0;
    for (const game_production::SceneEntity* p = e ? scene.Find(e->data.parent) : nullptr; p && steps++ <= scene.Entities().size();
         p = scene.Find(p->data.parent)) {
        if (!p->FindComponent(animator)) continue;
        const ClipList* list = ClipsOf(host, ModelOn(*p));
        if (!list || list->bones.empty()) return std::nullopt;
        std::vector<editor::inspector::Choice> out;
        out.push_back({"", Tr(L"(付けない)")});
        for (const std::string& b : list->bones) out.push_back({b, Utf8ToWide(b)});
        return out;
    }
    return std::nullopt;
}

// 骨の木 (深さつき)。
std::vector<BoneRow> BoneRows(const ClipList& list) {
    std::vector<BoneRow> out;
    for (size_t i = 0; i < list.bones.size(); ++i) {
        const int p = i < list.parents.size() ? list.parents[i] : -1;
        out.push_back({list.bones[i], p, p >= 0 && static_cast<size_t>(p) < out.size() ? out[static_cast<size_t>(p)].depth + 1 : 0});
    }
    return out;
}

// 骨の木を、深さで字下げした選択肢に (T1: ▾ で骨の木。docs/ANIMATION.md 段階 6)。先頭は `none`。
std::vector<editor::inspector::Choice> BoneTreeChoices(const ClipList& list, std::wstring none) {
    std::vector<editor::inspector::Choice> out;
    out.push_back({"", std::move(none)});
    for (const BoneRow& b : BoneRows(list)) out.push_back({b.name, BoneTreeLabel(b)});
    return out;
}

std::optional<std::vector<editor::inspector::Choice>> BoneTreeOf(editor::SoftwareHost& host, const game_production::Scene& scene, int entity,
                                                                 std::wstring none);

// IK の鎖の骨と腰の骨: 同じエンティティのメッシュのモデルの骨の木。モデルが無い・読めないときは文字の欄。
std::optional<std::vector<editor::inspector::Choice>> IkChoices(editor::SoftwareHost& host, const game_production::Scene& scene, int entity,
                                                                const reflect::FieldPath& path) {
    const bool chainBone = path.size() == 3 && path[0] == FieldOf<AnimatorIk>("chains") && path[2] == FieldOf<IkChain>("bone");
    const bool pelvis = path.size() == 1 && path[0] == FieldOf<AnimatorIk>("pelvis");
    if (!chainBone && !pelvis) return std::nullopt;
    return BoneTreeOf(host, scene, entity, pelvis ? Tr(L"(下げない)") : Tr(L"(選んでいない)"));
}

// 揺れる骨の鎖と当たりの骨: 同じエンティティのメッシュのモデルの骨の木。
std::optional<std::vector<editor::inspector::Choice>> SpringChoices(editor::SoftwareHost& host, const game_production::Scene& scene, int entity,
                                                                    const reflect::FieldPath& path) {
    const bool chainBone = path.size() == 3 && path[0] == FieldOf<SpringBones>("chains") && path[2] == FieldOf<SpringChain>("bone");
    const bool colliderBone = path.size() == 3 && path[0] == FieldOf<SpringBones>("colliders") && path[2] == FieldOf<SpringCollider>("bone");
    if (!chainBone && !colliderBone) return std::nullopt;
    return BoneTreeOf(host, scene, entity, Tr(L"(選んでいない)"));
}

std::optional<std::vector<editor::inspector::Choice>> BoneTreeOf(editor::SoftwareHost& host, const game_production::Scene& scene, int entity,
                                                                 std::wstring none) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const ClipList* list = e ? ClipsOf(host, ModelOn(*e)) : nullptr;
    if (!list || list->bones.empty()) return std::nullopt;
    return BoneTreeChoices(*list, std::move(none));
}

// --- シーンビューのプレビュー --------------------------------------------------------------
constexpr float kBarH = 40.f, kBarMaxW = 480.f, kTimeW = 104.f;

const Animator* AnimatorOn(const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = entity != 0 ? scene.Find(entity) : nullptr;
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Animator>().name) : nullptr;
    return c && c->Known() ? static_cast<const Animator*>(c->value.Get()) : nullptr;
}

// 選んだアニメーター (プレビューの時計の持ち主) があるときだけ、絵の左下に。
std::optional<ui::Rect> PreviewArea(const ui::Rect& view, const game_production::SceneViewHost& host) {
    const PreviewClock& clock = EditorPreview();
    if (clock.entity == 0 || std::find(host.selection.begin(), host.selection.end(), clock.entity) == host.selection.end()) return std::nullopt;
    if (!AnimatorOn(host.scene, clock.entity)) return std::nullopt;
    const float wdt = std::min(kBarMaxW, view.w - 24);
    if (wdt < 220 || view.h < 3 * kBarH) return std::nullopt;
    return ui::Rect{view.x + 12, view.Bottom() - 12 - kBarH, wdt, kBarH};
}

// ▶ / ‖ ・クリップの名前・時間のつまみ・今の時刻 / 長さ。
void DrawPreviewBar(ui::Context& c, const ui::Rect& at, game_production::SceneViewHost& host) {
    PreviewClock& clock = EditorPreview();
    const Animator* a = AnimatorOn(host.scene, clock.entity);
    if (!a) return;
    w::DrawSurface(c, at, w::Surface::Popup);
    const ui::Rect in = at.Inset(6);
    const ui::Rect play{in.x, in.y, in.h, in.h};
    if (w::IconButton(c, "anim_preview.play", play, clock.paused ? w::Icon::Play : w::Icon::Pause, clock.hasClip)) {
        TogglePreview(clock, a->speed, clock.duration, a->loop);
        c.RequestRedraw();
    }
    ui::TextStyle ts;
    ts.size = 12;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    const float x = play.Right() + 8;
    if (!clock.hasClip) {
        const std::wstring why = clock.clip.empty() ? Tr(L"動かせるクリップがありません (骨とクリップのあるモデルを「メッシュ (3D モデル)」に)")
                                                    : TrF(L"モデルにクリップ「{}」がありません", Utf8ToWide(clock.clip));
        c.P().Text({x, in.y, in.Right() - x, in.h}, why, ts);
        return;
    }
    const float nameW = std::min(120.f, in.w * 0.22f);
    ui::TextStyle name = ts;
    name.color = theme::Text;
    c.P().Text({x, in.y, nameW, in.h}, Utf8ToWide(clock.clip), name);
    const ui::Rect slider{x + nameW + 8, in.y, in.Right() - kTimeW - 8 - (x + nameW + 8), in.h};
    if (slider.w > 30) {
        float t = clock.time;
        if (w::Slider(c, "anim_preview.time", slider, t, 0.f, std::max(clock.duration, 1e-3f))) {
            SeekPreview(clock, t, clock.duration);
            c.RequestRedraw();
        }
    }
    ui::TextStyle time = ts;
    time.h = ui::HAlign::Right;
    c.P().Text({in.Right() - kTimeW, in.y, kTimeW, in.h}, TrF(L"{:.2f} / {:.2f} 秒", clock.time, clock.duration), time);
}

}  // namespace

std::vector<std::string> ModelClipNames(editor::SoftwareHost& host, const game_production::Scene& scene, int entity) {
    std::vector<std::string> out;
    const game_production::SceneEntity* e = scene.Find(entity);
    const ClipList* list = e ? ClipsOf(host, ModelOn(*e)) : nullptr;
    if (list) {
        for (const auto& [name, seconds] : list->clips) out.push_back(name);
    }
    return out;
}

std::vector<std::string> ModelBoneNames(editor::SoftwareHost& host, const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const ClipList* list = e ? ClipsOf(host, ModelOn(*e)) : nullptr;
    return list ? list->bones : std::vector<std::string>{};
}

std::vector<BoneRow> ModelBoneTree(editor::SoftwareHost& host, const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const ClipList* list = e ? ClipsOf(host, ModelOn(*e)) : nullptr;
    return list ? BoneRows(*list) : std::vector<BoneRow>{};
}

// --- アニメーション タブの口 (TabProvider.h) ----------------------------------------------------------------
std::optional<game_x_animation_tab::TabTarget> FindAnimator(const game_production::SceneViewHost& host) {
    const std::string type = reflect::TypeOf<Animator>().name;
    for (const int id : host.selection) {
        const game_production::SceneEntity* e = host.scene.Find(id);
        const game_production::Component* comp = e ? e->FindComponent(type) : nullptr;
        if (!comp || !comp->Known()) continue;
        const auto& a = *static_cast<const Animator*>(comp->value.Get());
        return game_x_animation_tab::TabTarget{id, e->data.name, a.rules, a.run.get()};
    }
    return std::nullopt;
}
float AnimatorFraction(const game_production::SceneViewHost&, int, const animation::RulesRun& run) {
    return StateFraction(static_cast<const AnimatorRun&>(run));
}
std::vector<std::string> AnimatorClips(game_production::SceneViewHost& host, int entity) { return ModelClipNames(host.host, host.scene, entity); }
void SetAnimatorRules(game_production::SceneViewHost& host, int entity, const AssetRef& ref) {
    const reflect::TypeDesc& type = reflect::TypeOf<Animator>();
    host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{FieldOf<Animator>("rules")}, json::Value(std::string()),
                                                                       json::Value(ref.guid), host.component(entity, type.name), "状態とルールを作る", 0),
                             false);
}
std::vector<game_x_animation_tab::TabLayer> AnimatorLayers(const animation::RulesRun& run) {
    std::vector<game_x_animation_tab::TabLayer> out;
    for (const AnimatorRun::Layer& l : static_cast<const AnimatorRun&>(run).layers) out.push_back({&l, l.weight});
    return out;
}
std::vector<game_x_animation_tab::TabBone> AnimatorBones(game_production::SceneViewHost& host, int entity) {
    std::vector<game_x_animation_tab::TabBone> out;
    for (const BoneRow& b : ModelBoneTree(host.host, host.scene, entity)) out.push_back({b.name, b.parent, b.depth});
    return out;
}
std::unique_ptr<game_x_animation_tab::TabPreviewer> MakeTabPreview() { return std::make_unique<TabPreview>(); }

// --- シーンビューの骨の線 (game_x_3d の PoseLines.h): IK の鎖と目標・揺れる骨の鎖と当たりの球 ------------------
// (ROADMAP 作る順 1。2026-12-07)。骨の場所は今の姿勢 (プレビューの再生中も Play 中も)。

using game_production::DebugDraw;
using game_production::DebugSpace;
using space3d::Mat4;
using space3d::operator+;
using space3d::operator-;
using space3d::operator*;

Vec3 PositionOf(const Mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }
float Length(Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
// 行列の大きさ (3 つの軸の長さの平均): 印と球の大きさをエンティティの大きさに合わせる。
float ScaleOf(const Mat4& m) {
    const float s = (Length({m.m[0][0], m.m[0][1], m.m[0][2]}) + Length({m.m[1][0], m.m[1][1], m.m[1][2]}) + Length({m.m[2][0], m.m[2][1], m.m[2][2]})) / 3.f;
    return std::isfinite(s) && s > 0 ? s : 1.f;
}

void Segment(DebugDraw& out, Vec3 a, Vec3 b, Color c) { out.Add(DebugSpace::Space3D, a, b, c, 0); }
// 3 本の軸の十字 (骨の先・目標の印)。
void Cross(DebugDraw& out, Vec3 p, float half, Color c) {
    Segment(out, {p.x - half, p.y, p.z}, {p.x + half, p.y, p.z}, c);
    Segment(out, {p.x, p.y - half, p.z}, {p.x, p.y + half, p.z}, c);
    Segment(out, {p.x, p.y, p.z - half}, {p.x, p.y, p.z + half}, c);
}
// 球 (X・Y・Z のまわりの 3 つの円。スクリプトの rm::Debug::Sphere と同じ形)。
void WireSphere(DebugDraw& out, Vec3 c, float r, Color col) {
    if (!(r > 0) || !std::isfinite(r)) return;
    constexpr int kSegments = 24;
    for (int axis = 0; axis < 3; ++axis) {
        auto at = [&](int i) {
            const float t = 6.2831853f * static_cast<float>(i) / kSegments;
            const float u = std::cos(t) * r, v = std::sin(t) * r;
            return axis == 0 ? Vec3{c.x, c.y + u, c.z + v} : axis == 1 ? Vec3{c.x + u, c.y, c.z + v} : Vec3{c.x + u, c.y + v, c.z};
        };
        for (int i = 0; i < kSegments; ++i) Segment(out, at(i), at(i + 1), col);
    }
}

template <class T>
const T* ComponentOn(const game_production::SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

// 骨 `root` の下の骨を全部、親から子への線で (揺れる鎖: その骨の下を揺らす)。親が先に並ぶので 1 回のループで足りる。
void BelowLines(const space3d::Skeleton& sk, std::span<const Mat4> bones, int root, Color c, DebugDraw& out) {
    if (root < 0) return;
    std::vector<bool> under(sk.bones.size(), false);
    under[static_cast<size_t>(root)] = true;
    for (size_t i = static_cast<size_t>(root) + 1; i < sk.bones.size(); ++i) {
        const int parent = sk.bones[i].parent;
        if (parent < 0 || !under[static_cast<size_t>(parent)]) continue;
        under[i] = true;
        Segment(out, PositionOf(bones[static_cast<size_t>(parent)]), PositionOf(bones[i]), c);
    }
}

void BoneChainLines(const game_production::Scene& scene, const game_x_3d::PosedModel& m, DebugDraw& out) {
    const game_production::SceneEntity* e = scene.Find(m.entity);
    if (!e || !m.skin || m.bones.size() != m.skin->skeleton.bones.size()) return;
    const space3d::Skeleton& sk = m.skin->skeleton;
    const Mat4 world = game_x_3d::WorldMatrixOf(scene, m.entity);
    const float mark = 0.04f * ScaleOf(world);  // 十字の半分の長さ
    auto at = [&](int bone) { return PositionOf(m.bones[static_cast<size_t>(bone)]); };
    if (const AnimatorIk* ik = ComponentOn<AnimatorIk>(*e)) {
        const Color col = theme::SceneIk(), dim = theme::SceneIkInner();
        for (const IkChain& ch : ik->chains) {
            const int bone = sk.Find(ch.bone);
            if (bone < 0) continue;
            const Vec3 tip = at(bone);
            if (ch.kind == IkKind::TwoBone) {
                // 先の骨 → 親 (膝・肘) → 親の親 (腿・二の腕)。曲げる向きは親から薄い線で (上の骨の長さの半分)。
                const int mid = sk.bones[static_cast<size_t>(bone)].parent;
                const int root = mid >= 0 ? sk.bones[static_cast<size_t>(mid)].parent : -1;
                if (mid >= 0) Segment(out, at(mid), tip, col);
                if (root >= 0) {
                    Segment(out, at(root), at(mid), col);
                    const Vec3 pole = space3d::TransformPoint(world, ch.pole) - space3d::TransformPoint(world, {0, 0, 0});
                    const float len = Length(pole);
                    if (len > 1e-6f) {
                        const float k = 0.5f * Length(at(mid) - at(root)) / len;
                        Segment(out, at(mid), at(mid) + pole * k, dim);
                    }
                }
            }
            Cross(out, tip, mark, col);
            // 目標のエンティティ: その場所 (+ ずれ) に十字と、骨の先からの薄い線。地面とスクリプトの目標は動かしてみるまで分からない。
            if (ch.goal == IkGoal::Entity && ch.target.id != 0 && ch.target.id <= 0x7fffffffu) {
                const int target = static_cast<int>(ch.target.id);
                if (target != m.entity && scene.Find(target)) {
                    const Vec3 goal = space3d::TransformPoint(game_x_3d::WorldMatrixOf(scene, target), ch.offset);
                    Cross(out, goal, mark * 1.5f, col);
                    Segment(out, tip, goal, dim);
                }
            }
        }
    }
    if (const SpringBones* springs = ComponentOn<SpringBones>(*e)) {
        const Color col = theme::SceneSpring(), dim = theme::SceneSpringInner();
        for (const SpringChain& ch : springs->chains) BelowLines(sk, m.bones, sk.Find(ch.bone), col, out);
        auto collider = [&](std::string_view boneName, Vec3 offset, float radius) {
            const int bone = sk.Find(boneName);
            if (bone < 0) return;
            const Mat4& b = m.bones[static_cast<size_t>(bone)];
            WireSphere(out, space3d::TransformPoint(b, offset), radius * ScaleOf(world), dim);
        };
        for (const SpringCollider& c : springs->colliders) collider(c.bone, c.offset, c.radius);
        if (springs->useModel) {  // (モデルの揺れの設定: AnimatorSprings.cpp の Build と同じ読み方)
            for (const space3d::SpringChainSetting& ch : m.skin->springs) {
                if (ch.joints.empty()) continue;
                if (ch.below) {
                    BelowLines(sk, m.bones, sk.Find(ch.joints[0].bone), col, out);
                    continue;
                }
                for (size_t k = 1; k < ch.joints.size(); ++k) {
                    const int a = sk.Find(ch.joints[k - 1].bone), b = sk.Find(ch.joints[k].bone);
                    if (a >= 0 && b >= 0) Segment(out, at(a), at(b), col);
                }
            }
            for (const space3d::SpringColliderSetting& c : m.skin->springColliders) collider(c.bone, c.offset, c.radius);
        }
    }
}

std::wstring BoneTreeLabel(const BoneRow& row) {
    std::wstring out;
    for (int k = 0; k < row.depth; ++k) out += L"\u3000";
    return out + Utf8ToWide(row.name);
}

void RegisterEditor(editor::PluginRegistry& registry) {
    // アニメーション タブ (ゲーム制作 × アニメーション タブ) に、選んだ 3D のアニメーターを答える。
    static const game_x_animation_tab::TabProvider kTabProvider{&FindAnimator, &AnimatorFraction, &AnimatorClips, &SetAnimatorRules,
                                                               &AnimatorLayers, &AnimatorBones, &MakeTabPreview, true};
    registry.Contribute(game_x_animation_tab::kTabProviderPoint, kTabProvider);
    // アニメーターのクリップの欄: モデルのクリップから選ぶ。
    static const game_production::ComponentLook kLook{.type = &reflect::TypeOf<Animator>, .choices = &ClipChoices,
                                                       .help = editor::HelpPage("rm_engine/game_x_animation/animator")};
    registry.Contribute(game_production::kComponentLookPoint, kLook);
    // 骨に付ける の骨の欄: 祖先のアニメーターのモデルの骨から選ぶ。
    static const game_production::ComponentLook kAttachLook{.type = &reflect::TypeOf<BoneAttach>, .choices = &BoneChoices,
                                                             .help = editor::HelpPage("rm_engine/game_x_animation/bone_attach")};
    registry.Contribute(game_production::kComponentLookPoint, kAttachLook);
    // IK の鎖の骨・腰の骨: 同じエンティティのモデルの骨の木から。
    static const game_production::ComponentLook kIkLook{.type = &reflect::TypeOf<AnimatorIk>, .choices = &IkChoices};
    registry.Contribute(game_production::kComponentLookPoint, kIkLook);
    static const game_production::ComponentLook kSpringLook{.type = &reflect::TypeOf<SpringBones>, .choices = &SpringChoices};
    registry.Contribute(game_production::kComponentLookPoint, kSpringLook);
    // 止まっているシーンビューで、選んだアニメーターを流して見る。
    static const game_x_3d::SceneOverlayInfo kOverlay{&PreviewArea, &DrawPreviewBar};
    registry.Contribute(game_x_3d::kSceneOverlayPoint, kOverlay);
    // シーンビューに IK の鎖と目標・揺れる骨の鎖と当たりの球 (今の姿勢の骨の場所で)。
    static const game_x_3d::PoseLinesInfo kPoseLines{&BoneChainLines};
    registry.Contribute(game_x_3d::kPoseLinesPoint, kPoseLines);
}

}  // namespace rm::game_x_animation
