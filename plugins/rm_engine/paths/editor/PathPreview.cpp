// 試し見 (docs/PATH.md 1 章・6 章): 部品「道に沿って動く」のインスペクターの、道のどこかのつまみと ▶ / ■。
// Play せずに、その物を道の上に置く (カメラならゲームビューもそこから見える)。つまみを離す / ■ / 別の物を選ぶ /
// Play / 編集 (Undo の履歴が動く) で元に戻す。Undo に積まず、未保存にもせず、保存は元の値で書く
// (ゲーム制作の ComponentPanelHost::hold)。置くのは道の口 rm_engine.path.space (道 × 3D・道 × 2D が差し出す)。

#include "rm_engine/paths/editor/Register.h"

#include "base/Json.h"
#include "core/reflect/Data.h"
#include "editor/lang/Lang.h"
#include "editor/help/HelpPage.h"
#include "editor/plugin/Software.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/paths/editor/PathEdit.h"
#include "rm_engine/paths/runtime/PathSpace.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rm::path {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using editor::Tr;
using editor::TrF;
using game_production::ComponentPanelHost;
using game_production::Scene;

constexpr float kRowH = 28.f;
constexpr const char* kSliderId = "path_preview.at";

// 試し見の前の、その物の部品の値 (Transform も Transform 2D も同じに扱う: 道の核は空間を知らない)。
// 戻すのは、試し見が書いたままの部品だけ (その間にほかの所が変えた値は残す)。
struct Snapshot {
    int entity = 0;
    struct Part {
        std::string type;
        size_t nth = 0;
        json::Value before;
        std::optional<json::Value> placed;  // 試し見が最後に書いた値 (書いていない: nullopt)
    };
    std::vector<Part> parts;
};

json::Value SaveOf(const game_production::Component& c) { return reflect::Save(*c.value.Type(), c.value.Get(), &c.unknowns); }

std::shared_ptr<Snapshot> TakeSnapshot(const Scene& scene, int entity) {
    auto s = std::make_shared<Snapshot>();
    s->entity = entity;
    if (const game_production::SceneEntity* e = scene.Find(entity)) {
        for (const game_production::Component& c : e->components) {
            if (c.Known()) s->parts.push_back({c.type, e->NthOf(c), SaveOf(c), std::nullopt});
        }
    }
    return s;
}

// 置いた後: 変わった部品の、今の値を覚える。
void NotePlaced(const Scene& scene, Snapshot& s) {
    const game_production::SceneEntity* e = scene.Find(s.entity);
    if (!e) return;
    for (Snapshot::Part& p : s.parts) {
        const game_production::Component* c = e->FindComponent(p.type, p.nth);
        if (!c || !c->Known()) continue;
        json::Value now = SaveOf(*c);
        if (now != p.before) p.placed = std::move(now);
    }
}

// 元の値に戻す (試し見が書いたままのものだけ)。保存の写しにも当てる。
void Restore(Scene& scene, const Snapshot& s) {
    game_production::SceneEntity* e = scene.Find(s.entity);
    if (!e) return;
    for (const Snapshot::Part& p : s.parts) {
        if (!p.placed) continue;
        game_production::Component* c = e->FindComponent(p.type, p.nth);
        if (!c || !c->Known() || SaveOf(*c) != *p.placed) continue;
        reflect::Load(*c->value.Type(), c->value.Get(), p.before, &c->unknowns);
    }
}

// 試し見の今 (エディターで 1 つ)。
struct Preview {
    int entity = 0;             // つまみを見せている「道に沿って動く」の物
    float fraction = 0;         // つまみ (道の長さの割合)
    bool fractionSet = false;   // (最初は「始める所」)
    uint64_t hold = 0;          // ゲーム制作の試し見の番号 (0: 試し見していない)
    std::shared_ptr<Snapshot> snapshot;
    PreviewRun run;             // ▶ の進み
    double lastTime = -1;
    bool dragging = false;      // つまみを押している
};
Preview& State() {
    static Preview p;
    return p;
}

void Stop(const ComponentPanelHost& h, Preview& st) {
    if (st.hold != 0) h.release(st.hold);
    st.hold = 0;
    st.snapshot.reset();
    st.run.playing = false;
    st.dragging = false;
}

// その物のワールドの枠を答えた空間 (null: どの空間の物でもない)。
const PathSpaceInfo* SpaceOf(const ComponentPanelHost& h, int entity, PathFrame& frame) {
    for (const auto& s : h.host->Registry().Contributions<PathSpaceInfo>(kPathSpacePoint)) {
        if (s.item->frame && s.item->place && s.item->frame(*h.scene, entity, frame)) return s.item;
    }
    return nullptr;
}

// 試し見できるか。できるときは道の線と枠と空間。できないときは理由 (画面の言葉)。
struct Target {
    std::wstring why;
    int path = 0;
    PathLine line;
    PathFrame frame;
    bool flat = false;
    const PathSpaceInfo* mover = nullptr;  // 動く物の空間
};
Target FindTarget(const ComponentPanelHost& h, int entity, const PathFollower& f) {
    Target t;
    t.path = FollowedPath(*h.scene, f);
    if (t.path == 0) {
        t.why = Tr(L"「道」に道の物を選ぶと、ここで道の上に置いて見られます");
        return t;
    }
    const PathSpaceInfo* space = SpaceOf(h, t.path, t.frame);
    PathFrame own;
    t.mover = SpaceOf(h, entity, own);
    if (!space || !t.mover) {
        t.why = Tr(L"この物と道の物に Transform (3D か 2D) が要ります");
        return t;
    }
    t.flat = space->flat;
    t.line = BakePath(*PathOn(*h.scene, t.path), t.flat);
    if (!t.line.Valid()) t.why = Tr(L"道の点が 2 つ未満か、道に長さがありません");
    return t;
}

// 道のり `distance` に置く (Play と同じ決まりで位置と向き)。
void PlaceAt(const ComponentPanelHost& h, Preview& st, int entity, const Target& t, float distance, int moving) {
    const PathFollower* f = FollowerOn(*h.scene, entity);
    if (!f || !st.snapshot) return;
    const FollowerPose pose = FollowerPoseAt(t.line, t.frame, *f, distance, moving, t.flat);
    const Vec3 offsetDeg = f->facingOffset;  // (置くと部品が書き換わる前に写す)
    t.mover->place(*h.scene, entity, pose.position, pose.face ? &*pose.face : nullptr, pose.up, offsetDeg);
    NotePlaced(*h.scene, *st.snapshot);
    h.host->Redraw();
}

void Begin(const ComponentPanelHost& h, Preview& st, int entity) {
    if (st.hold != 0 && h.holding(st.hold)) return;
    st.snapshot = TakeSnapshot(*h.scene, entity);
    st.hold = h.hold([snap = st.snapshot](Scene& scene) { Restore(scene, *snap); });
}

int Sign(float v) { return v < 0 ? -1 : 1; }

std::wstring PanelNote() {
    return Tr(L"つまみ: 道のそこに置いて見る (離すと戻る)。▶: 速さで道を動かして見る (■ で戻る)。カメラならゲームビューもそこから見えます。試し見は「道」の上だけ (枝と合流へは行きません)。Undo には入らず、保存もされません");
}

float PanelHeight(ui::Context& c, float width) {
    return kRowH + 6 + std::ceil(c.P().TextHeight(PanelNote(), 11, width)) + 4;
}

void DrawPanel(ui::Context& c, const ui::Rect& r, const ComponentPanelHost& h, int entity) {
    Preview& st = State();
    if (!h.host || !h.scene) return;
    if (st.entity != entity) {  // 別の物を見せた: 前の試し見はやめる
        Stop(h, st);
        st = Preview{};
        st.entity = entity;
    }
    if (st.hold != 0 && !h.holding(st.hold)) {  // ゲーム制作が戻した (選択・Play・Undo / 編集)
        st.hold = 0;
        st.snapshot.reset();
        st.run.playing = false;
    }
    const PathFollower* f = FollowerOn(*h.scene, entity);
    if (!f) return;
    if (!st.fractionSet) {
        st.fraction = std::clamp(std::isfinite(f->start) ? f->start : 0.f, 0.f, 1.f);
        st.fractionSet = true;
    }
    const Target t = FindTarget(h, entity, *f);
    const bool ok = t.why.empty();
    if (!ok && st.hold != 0) Stop(h, st);

    ui::TextStyle ts;
    ts.size = 12;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    const ui::Rect play{r.x, r.y, kRowH, kRowH};
    const bool on = st.hold != 0;
    if (w::IconToggle(c, "path_preview.play", play, on ? w::Icon::Stop : w::Icon::Play, on, ok,
                      on ? Tr(L"試し見をやめて元に戻す") : Tr(L"速さで道を動かして見る"))) {
        if (on) {
            Stop(h, st);
        } else {
            Begin(h, st, entity);
            st.run = PreviewRun{};
            st.run.distance = st.fraction * t.line.length;
            st.run.playing = true;
            st.lastTime = c.Time();
            PlaceAt(h, st, entity, t, st.run.distance, Sign(f->speed));
        }
        c.RequestRedraw();
    }
    constexpr float kValueW = 48.f;
    const ui::Rect slider{play.Right() + 8, r.y, std::max(0.f, r.w - kRowH - 16 - kValueW), kRowH};
    if (ok && slider.w > 30) {
        float v = st.fraction;
        w::Slider(c, kSliderId, slider, v, 0.f, 1.f);
        const bool held = c.Active() != 0 && c.Active() == c.MakeId(kSliderId);
        if (held) {
            if (!st.dragging) {  // 押した: ▶ を止めて、そこへ置く
                st.dragging = true;
                st.run.playing = false;
                Begin(h, st, entity);
            }
            st.fraction = v;
            PlaceAt(h, st, entity, t, v * t.line.length, Sign(f->speed));
        } else if (st.dragging) {  // 離した: 元に戻す
            Stop(h, st);
        }
    }
    if (ok && st.run.playing && st.hold != 0 && !st.dragging) {
        const double now = c.Time();
        const float dt = st.lastTime < 0 ? 0.f : static_cast<float>(std::clamp(now - st.lastTime, 0.0, 0.1));
        st.lastTime = now;
        StepPreview(t.line, *PathOn(*h.scene, t.path), *f, dt, st.run);
        st.fraction = t.line.length > 0 ? st.run.distance / t.line.length : 0.f;
        PlaceAt(h, st, entity, t, st.run.distance, st.run.dir * Sign(f->speed));
        if (st.run.playing) c.RequestAnimation();  // (端で止まったら、■ までそこにいる)
    }
    ui::TextStyle value = ts;
    value.h = ui::HAlign::Right;
    if (ok) c.P().Text({r.Right() - kValueW, r.y, kValueW, kRowH}, TrF(L"{:.0f}%", st.fraction * 100.f), value);
    if (!ok) c.P().Text({slider.x, r.y, r.Right() - slider.x, kRowH}, t.why, ts);
    ui::TextStyle note;
    note.size = 11;
    note.color = theme::TextFaint;
    note.wrap = true;
    note.v = ui::VAlign::Top;
    c.P().Text({r.x, r.y + kRowH + 6, r.w, r.h - kRowH - 6}, PanelNote(), note);
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    using editor::TrKey;
    static const game_production::ComponentLook kFollower{
        .type = &reflect::TypeOf<PathFollower>,
        .panelTitle = TrKey(L"試し見"),
        .panelHeight = &PanelHeight,
        .panel = &DrawPanel,
        .help = editor::HelpPage("rm_engine/paths/components"),
    };
    registry.Contribute(game_production::kComponentLookPoint, kFollower);
}

}  // namespace rm::path
