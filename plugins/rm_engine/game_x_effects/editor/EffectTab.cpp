#include "rm_engine/game_x_effects/editor/EffectTab.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/effects/runtime/Effect.h"
#include "rm_engine/game_x_effects/runtime/EffectDraw.h"
#include "rm_engine/game_x_effects/runtime/EffectInstance.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"
#include "rm_engine/game_x_particles/runtime/ParticleDraw.h"
#include "rm_engine/space3d/editor/Preview3D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rm::game_x_effects {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using editor::TrU8;
using effects::Effect;
using effects::EffectItem;
using effects::ItemKind;
using ui::Rect;

constexpr float kPad = 8, kRow = 26, kHeadW = 230, kGap = 6, kEdge = 5;
constexpr float kScrubStep = 1.f / 30.f;  // 目盛りで時刻を飛ばした時、始めから粒を進め直す刻み
constexpr int kScrubSteps = 300;            // その上限 (10 秒分)

float RoundTime(float t) { return std::clamp(std::round(t * 100.f) / 100.f, 0.f, 3600.f); }

// `ref` のエフェクト (エディターが今持っているコピー) を変えて、履歴に積む。`change` が false: 変えない。
bool EditEffect(editor::SoftwareHost& host, const AssetRef& ref, const std::string& label, uint64_t merge, const std::function<bool(Effect&)>& change) {
    const auto bytes = host.AssetContent(ref);
    if (!bytes) return false;
    reflect::Unknowns unknowns;
    std::string err;
    auto effect = effects::ReadEffect(*bytes, &err, &unknowns);
    if (!effect) {
        log::Warn("エフェクトのファイルを読めないので、変えられません: {}", err);
        return false;
    }
    if (!change(*effect)) return false;
    std::string after = effects::WriteEffect(*effect, &unknowns);
    if (after == *bytes) return false;
    host.History().Push(std::make_unique<editor::AssetContentCommand>(host, ref, *bytes, std::move(after), label, merge), false);
    return true;
}

// インスペクターに出している材料 (インスペクターの関数が生かす。タブではない)。
struct ItemInspect {
    editor::SoftwareHost* host = nullptr;
    AssetRef ref;
    size_t index = 0;
    std::string bytes;  // `copy` を読んだ元
    EffectItem copy;
};

editor::Inspectable ItemInspectable(std::shared_ptr<ItemInspect> s) {
    editor::Inspectable in;
    in.title = Tr(L"エフェクトの材料");
    in.blocks = [s] {
        editor::InspectBlock b{&reflect::TypeOf<EffectItem>(),
                               [s]() -> reflect::EditTarget {
                                   const auto bytes = s->host->AssetContent(s->ref);
                                   if (!bytes) return {};
                                   if (*bytes != s->bytes) {
                                       std::string err;
                                       const auto e = effects::ReadEffect(*bytes, &err);
                                       if (!e || s->index >= e->items.size()) return {};
                                       s->copy = e->items[s->index];
                                       s->bytes = *bytes;
                                   }
                                   return {&s->copy, nullptr};
                               },
                               {}, Tr(L"時刻と長さは「エフェクト」のタブの帯をドラッグしても変えられます"), {}};
        b.onEdit = [s](editor::InspectBlock::Change ch) {
            EditEffect(*s->host, s->ref, ch.label, ch.merge, [&](Effect& e) {
                if (s->index >= e.items.size()) return false;
                const reflect::PathTarget pt = reflect::Resolve(reflect::TypeOf<EffectItem>(), &e.items[s->index], nullptr, ch.path);
                if (pt.field) reflect::LoadField(*pt.field, pt.owner, ch.after, nullptr, nullptr);
                return pt.field != nullptr;
            });
        };
        return std::vector<editor::InspectBlock>{std::move(b)};
    };
    return in;
}

// 材料の種類の名前。
std::wstring KindName(ItemKind k) {
    switch (k) {
        case ItemKind::Particle: return Tr(L"パーティクル");
        case ItemKind::Board: return Tr(L"板");
        case ItemKind::Ring: return Tr(L"輪っか");
    }
    return {};
}

// 見本のエフェクト (材料の名前は画面の言語で)。
Effect Made(const effects::EffectPreset& preset) {
    Effect e = preset.make();
    for (EffectItem& item : e.items) item.name = TrU8(item.name);
    return e;
}

class EffectTab final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, game_production::SceneViewHost& host) override {
        if (r.w < 40 || r.h < 40) return;
        host_ = &host.host;
        const std::optional<Target> target = FindTarget(host);
        if (!target) {
            Note(c, r.Inset(24), Tr(L"部品「エフェクト」を付けた物を選ぶと、そのエフェクトをここで作れます。階層の右クリックの「追加 ▸ エフェクト ▸ エフェクト」で、部品の付いた物を置けます。"));
            return;
        }
        if (target->effect.Empty()) {
            const Rect box = r.Inset(24);
            Note(c, {box.x, box.y, box.w, 60}, Tr(L"この部品「エフェクト」には、まだエフェクトのファイルがありません。作ると Assets/Effects に入り、ここで変えられます。"));
            const Rect create{box.x, box.y + 70, 200, 30};
            if (w::Button(c, "effects.create", create, Tr(L"エフェクトを作る …"), w::ButtonKind::Primary)) createMenu_.OpenAt(create.x, create.Bottom());
            if (const int chosen = std::exchange(chosenCreate_, -1); chosen >= 0) {
                CreateEffect(host, *target, effects::EffectPresets()[static_cast<size_t>(chosen)]);
            }
            Menus(c);
            return;
        }
        if (target->effect != ref_) {
            ref_ = target->effect;
            selected_ = -1;
            bytes_.clear();
            effect_.reset();
            time_ = 0;
            round_ = 0;
            playing_ = true;
            instance_.Reset();
        }
        Load(host);
        if (!effect_) {
            Note(c, r.Inset(24), TrF(L"エフェクトのファイルを読めません: {}", Utf8ToWide(loadError_)));
            return;
        }
        if (selected_ >= static_cast<int>(effect_->items.size())) selected_ = -1;
        const float length = effects::EffectLength(*effect_);

        // 帯: ファイルの名前・再生・時刻・くり返す・＋ 材料。
        const Rect top{r.x + kPad, r.y + kPad, r.w - 2 * kPad, 28};
        DrawToolbar(c, top, host, length);
        const float previewH = std::max(120.f, (r.h - top.h - 3 * kPad) * 0.45f);
        const Rect preview{r.x + kPad, top.Bottom() + 6, r.w - 2 * kPad, previewH};
        DrawPreview(c, preview, host, length);
        const float lowerY = preview.Bottom() + kPad;
        const float lowerH = r.Bottom() - kPad - lowerY;
        if (lowerH >= 40) DrawItems(c, {r.x + kPad, lowerY, r.w - 2 * kPad, lowerH}, host, length);
        // メニューが前のフレームで選んだもの (オーバーレイはこのビューを描いた後に動く)。
        if (const int chosen = std::exchange(chosenAdd_, -1); chosen >= 0) AddItem(host, chosen);
        Menus(c);
    }

private:
    struct Target {
        int entity = 0;
        AssetRef effect;
        std::string name;
    };

    static void Note(ui::Context& c, const Rect& r, const std::wstring& text) {
        ui::TextStyle ts;
        ts.wrap = true;
        ts.color = theme::TextDim;
        ts.v = ui::VAlign::Top;
        c.P().Text(r, text, ts);
    }

    // 部品「エフェクト」を持つ、最初に選んだ物。
    static std::optional<Target> FindTarget(const game_production::SceneViewHost& host) {
        const std::string type = reflect::TypeOf<EffectSource>().name;
        for (const int id : host.selection) {
            const game_production::SceneEntity* e = host.scene.Find(id);
            const game_production::Component* comp = e ? e->FindComponent(type) : nullptr;
            if (!comp || !comp->Known()) continue;
            return Target{id, static_cast<const EffectSource*>(comp->value.Get())->effect, e->data.name};
        }
        return std::nullopt;
    }

    // エディターが今持っているエフェクト (中身が変わった時だけ読み直す)。
    void Load(game_production::SceneViewHost& host) {
        const auto bytes = host.host.AssetContent(ref_);
        if (!bytes) {
            effect_.reset();
            loadError_ = TrU8("ファイルが見つかりません");
            return;
        }
        if (effect_ && *bytes == bytes_) return;
        bytes_ = *bytes;
        std::string err;
        auto e = effects::ReadEffect(*bytes, &err);
        if (!e) {
            effect_.reset();
            loadError_ = err;
            return;
        }
        effect_ = std::make_shared<const Effect>(std::move(*e));
    }

    bool Edit(const std::string& label, uint64_t merge, const std::function<bool(Effect&)>& change) {
        return host_ && EditEffect(*host_, ref_, label, merge, change);
    }
    uint64_t DragKey() const {
        const uint64_t k = editor::AssetContentCommand::MergeKey("effects.drag") ^ (gesture_ * 0x9E3779B97F4A7C15ull);
        return k == 0 ? 1 : k;
    }

    // --- 帯 -------------------------------------------------------------------------------------------------

    void DrawToolbar(ui::Context& c, const Rect& top, game_production::SceneViewHost& host, float length) {
        float x = top.x;
        if (w::IconButton(c, "effects.play", {x, top.y, top.h, top.h}, playing_ ? w::Icon::Pause : w::Icon::Play)) playing_ = !playing_;
        if (c.IsHovered({x, top.y, top.h, top.h})) w::Tooltip(c, playing_ ? Tr(L"止める") : Tr(L"再生する"));
        x += top.h + 2;
        if (w::IconButton(c, "effects.stop", {x, top.y, top.h, top.h}, w::Icon::Stop)) Restart(false);
        if (c.IsHovered({x, top.y, top.h, top.h})) w::Tooltip(c, Tr(L"始めに戻す"));
        x += top.h + 8;
        ui::TextStyle ts;
        ts.color = theme::Text;
        ts.bold = true;
        ts.v = ui::VAlign::Center;
        const std::wstring file = host.host.AssetFile(ref_).filename().wstring();
        c.P().Text({x, top.y, 220, top.h}, file, ts);
        x += 228;
        ui::TextStyle dim;
        dim.color = theme::TextDim;
        dim.v = ui::VAlign::Center;
        c.P().Text({x, top.y, 130, top.h}, TrF(L"{:.2f} / {:.2f} 秒", time_, length), dim);
        x += 136;
        bool loop = effect_->loop;
        if (w::Checkbox(c, "effects.loop", {x, top.y + 4, 120, 20}, loop, Tr(L"くり返す"))) {
            Edit(loop ? TrU8("くり返すにする") : TrU8("くり返さないにする"), 0, [loop](Effect& e) {
                e.loop = loop;
                return true;
            });
        }
        const float addW = 120;
        const Rect add{top.Right() - addW, top.y, addW, top.h};
        if (w::Button(c, "effects.add", add, Tr(L"＋ 材料"))) addMenu_.OpenAt(add.x, add.Bottom());
    }

    // --- プレビュー -------------------------------------------------------------------------------------------

    void Restart(bool play) {
        time_ = 0;
        ++round_;
        playing_ = play;
        instance_.Reset();
    }

    // 床の上 (原点) で再生する。止めている間は今の時刻の姿 (欄の編集がすぐ出る)。
    void DrawPreview(ui::Context& c, const Rect& r, game_production::SceneViewHost& host, float length) {
        platform::Gfx& gfx = host.host.Graphics();
        if (gfx.Generation() != generation_) {
            generation_ = gfx.Generation();
            instance_.Reset();
        }
        const double now = c.Time();
        const float elapsed = drawnAt_ < 0 ? 0.f : static_cast<float>(std::clamp(now - drawnAt_, 0.0, 0.1));
        drawnAt_ = now;
        instance_.Set(effect_);
        const auto read = [&host](const AssetRef& ref) { return host.host.AssetContent(ref); };
        const auto name = [&host](const AssetRef& ref) { return PathToUtf8(host.host.AssetFile(ref).filename().wstring()); };
        const auto particleOf = [&](const AssetRef& ref) { return assets_.Particle(ref, read, true); };
        const auto modules = [&](const particles::ParticleModule& m, std::string& file) { return assets_.Module(m, file, read, name, true); };
        // 床 (高さ 0 の平面) に粒が当たる。
        particles::CollisionShape ground{};
        ground.type = particles::CollisionType::Plane;
        ground.axisX[0] = 1;
        ground.axisY[1] = 1;
        ground.axisZ[2] = 1;
        particles::CollisionWorld collide;
        collide.shapes = std::span<const particles::CollisionShape>(&ground, 1);
        InstanceFrame f{.device = gfx.D3D(), .ctx = gfx.D3DContext(), .on = true, .collide = &collide};
        if (scrubTo_) {
            // 目盛りで時刻を飛ばした: 粒を始めから進め直す。
            time_ = *scrubTo_;
            scrubTo_.reset();
            instance_.Reset();
            ++round_;
            const int steps = std::min(kScrubSteps, static_cast<int>(std::ceil(time_ / kScrubStep)));
            for (int i = 1; i <= steps; ++i) {
                f.time = std::min(time_, static_cast<float>(i) * kScrubStep);
                f.round = round_;
                f.dt = kScrubStep;
                instance_.Advance(f, particleOf, modules);
            }
            f.dt = 0;
        } else if (playing_ && length > 0) {
            const float span = effect_->loop ? length : length + kPreviewRest;
            const effects::Stepped st = effects::StepTime(time_, elapsed, span, true);
            time_ = st.time;
            round_ += static_cast<uint32_t>(st.wraps);
            f.dt = elapsed;
        }
        f.time = time_;
        f.round = round_;
        instance_.Advance(f, particleOf, modules);
        for (const std::string& p : instance_.TakeProblems()) {
            if (told_.insert(p).second) log::Warn("{}", p);
        }
        const auto images = [this, &gfx, read](const AssetRef& ref) { return assets_.Image(ref, gfx, read, true); };
        std::vector<space3d::ExtraDraw> extras;
        extras.push_back([this, &images](const space3d::ExtraDrawContext& dc) { instance_.Draw(dc.ctx, game_x_particles::ViewOf(dc), images); });
        if (playing_) c.RequestAnimation();
        if (!preview_.Draw(c, r, gfx, "effects.preview", {{}, extras})) Note(c, r.Inset(12), Tr(L"3D の描画を始められませんでした。くわしくはコンソールを見てください。"));
    }

    // --- 材料の段 -------------------------------------------------------------------------------------------

    void DrawItems(ui::Context& c, const Rect& area, game_production::SceneViewHost& host, float length) {
        // 目盛りの長さ: 一番遅い終わりの少し先 (ドラッグの間は変えない: 帯が手の下から逃げない)。
        if (!(c.Active() != 0 && dragging_)) {
            dragging_ = false;
            viewLength_ = std::max(2.f, std::ceil(length + 0.5f));
        }
        const Rect head{area.x, area.y, kHeadW, w::kTimeStripHeight};
        const Rect ruler{area.x + kHeadW + kGap, area.y, std::max(10.f, area.w - kHeadW - kGap), w::kTimeStripHeight};
        ui::TextStyle ts;
        ts.color = theme::TextDim;
        ts.v = ui::VAlign::Center;
        c.P().Text({head.x + 4, head.y + 18, head.w - 8, 24}, TrF(L"材料 {} 個", effect_->items.size()), ts);
        w::DrawTimeStrip(c, ruler, viewLength_, time_);
        const auto rb = c.ButtonBehavior(c.MakeId("effects.ruler"), ruler);
        if (rb.held) {
            const float t = w::TimeStripTime(ruler, viewLength_, c.In().mouseX);
            if (std::abs(t - time_) > 1e-4f || rb.clicked) scrubTo_ = t;
            playing_ = false;
        }
        const Rect view{area.x, ruler.Bottom() + 4, area.w, std::max(0.f, area.Bottom() - ruler.Bottom() - 4)};
        const auto& items = effect_->items;
        const float contentH = kRow * static_cast<float>(items.size()) + 8;
        if (items.empty()) {
            ui::TextStyle ns;
            ns.wrap = true;
            ns.color = theme::TextDim;
            c.P().Text({view.x + 8, view.y + 8, view.w - 16, 60}, Tr(L"材料がありません。「＋ 材料」で板・輪・パーティクルを足します。"), ns);
            return;
        }
        const float scroll = w::BeginScroll(c, "effects.rows", view, contentH);
        c.PushClip(view);
        float y = view.y - scroll;
        std::optional<size_t> remove;
        std::optional<std::pair<size_t, size_t>> swap;
        for (size_t i = 0; i < items.size(); ++i, y += kRow) {
            if (y + kRow < view.y || y > view.Bottom()) continue;
            const Rect row{view.x, y, kHeadW, kRow};
            const Rect lane{ruler.x, y + 1, ruler.w, kRow - 2};
            DrawHeader(c, row, host, i, items[i], remove, swap);
            DrawLane(c, lane, host, i, items[i]);
        }
        w::DrawTimelineCursor(c, w::TimeStripX(ruler, viewLength_, time_), view.y, std::min(view.Bottom(), view.y - scroll + contentH));
        c.PopClip();
        w::EndScroll(c, "effects.rows", view, contentH);
        if (remove) {
            const size_t i = *remove;
            if (Edit(TrU8("材料を消す"), 0, [i](Effect& e) {
                    if (i >= e.items.size()) return false;
                    e.items.erase(e.items.begin() + static_cast<std::ptrdiff_t>(i));
                    return true;
                })) {
                selected_ = -1;
                instance_.Reset();
            }
        }
        if (swap) {
            const auto [a, b] = *swap;
            if (Edit(TrU8("材料の順を変える"), 0, [a, b](Effect& e) {
                    if (a >= e.items.size() || b >= e.items.size()) return false;
                    std::swap(e.items[a], e.items[b]);
                    return true;
                })) {
                if (selected_ == static_cast<int>(a)) Select(host, b);
                instance_.Reset();
            }
        }
    }

    // 段の頭: 使う・名前 (選ぶ)・上へ・下へ・消す。
    void DrawHeader(ui::Context& c, const Rect& row, game_production::SceneViewHost& host, size_t i, const EffectItem& item,
                    std::optional<size_t>& remove, std::optional<std::pair<size_t, size_t>>& swap) {
        const std::string key = std::format("effects.i{}", i);
        bool on = item.enabled;
        if (w::Checkbox(c, key + ".on", {row.x + 2, row.y + 4, 18, 18}, on, {})) {
            Edit(on ? TrU8("材料を使う") : TrU8("材料を使わない"), 0, [i, on](Effect& e) {
                if (i >= e.items.size()) return false;
                e.items[i].enabled = on;
                return true;
            });
        }
        const float buttons = 3 * kRow;
        const Rect label{row.x + 24, row.y, row.w - 24 - buttons, row.h};
        if (w::Selectable(c, key, label, selected_ == static_cast<int>(i)).clicked) Select(host, i);
        ui::TextStyle ts;
        ts.color = item.enabled ? theme::Text : theme::TextDim;
        ts.v = ui::VAlign::Center;
        c.P().Text({label.x + 6, label.y, label.w - 8, label.h}, std::format(L"{}「{}」", KindName(item.kind), Utf8ToWide(item.name)), ts);
        const size_t count = effect_->items.size();
        float bx = row.Right() - buttons;
        if (w::IconButton(c, key + ".up", {bx, row.y, kRow, kRow}, w::Icon::ChevronUp, i > 0)) swap = std::pair{i - 1, i};
        if (w::IconButton(c, key + ".down", {bx + kRow, row.y, kRow, kRow}, w::Icon::ChevronDown, i + 1 < count)) swap = std::pair{i, i + 1};
        if (w::IconButton(c, key + ".remove", {bx + 2 * kRow, row.y, kRow, kRow}, w::Icon::Close)) remove = i;
    }

    // 段の帯: 押すと選ぶ・ドラッグで時刻を動かす・端で長さを変える。
    void DrawLane(ui::Context& c, const Rect& lane, game_production::SceneViewHost& host, size_t i, const EffectItem& item) {
        w::DrawSurface(c, lane, w::Surface::Sunken, 3.f);
        const float mx = c.In().mouseX;
        const float a = item.start, b = item.start + item.duration;
        const float x0 = w::TimeStripX(lane, viewLength_, a), x1 = w::TimeStripX(lane, viewLength_, b);
        const Rect bar{x0, lane.y, std::max(4.f, x1 - x0), lane.h};
        const auto bb = c.ButtonBehavior(c.MakeId(std::format("effects.bar{}", i)), bar);
        const bool selected = selected_ == static_cast<int>(i);
        w::DrawTimelineSpan(c, bar, Utf8ToWide(item.name), selected, bb.hovered);
        if (bb.hovered) {
            c.SetCursor(mx < bar.x + kEdge || mx > bar.Right() - kEdge ? ui::Cursor::SizeWE : ui::Cursor::Arrow);
            w::Tooltip(c, TrF(L"{:.2f} 秒から {:.2f} 秒", a, b));
        }
        if (bb.held) {
            if (c.MousePressed()) {
                Select(host, i);
                ++gesture_;
                dragging_ = true;
                dragX_ = mx;
                dragFrom_ = {a, item.duration};
                dragEdge_ = mx < bar.x + kEdge ? -1 : mx > bar.Right() - kEdge ? 1 : 0;
            }
            const float perSecond = std::max(1.f, (lane.w - 16.f) / std::max(0.1f, viewLength_));
            const float dt = (mx - dragX_) / perSecond;
            if (std::abs(dt) > 0) {
                float start = dragFrom_[0], duration = dragFrom_[1];
                if (dragEdge_ == 0) start = RoundTime(dragFrom_[0] + dt);
                if (dragEdge_ < 0) {
                    const float end = dragFrom_[0] + dragFrom_[1];
                    start = std::min(RoundTime(dragFrom_[0] + dt), end - 0.01f);
                    duration = end - start;
                }
                if (dragEdge_ > 0) duration = std::max(0.01f, RoundTime(dragFrom_[1] + dt));
                Edit(TrU8("材料の時刻を変える"), DragKey(), [i, start, duration](Effect& e) {
                    if (i >= e.items.size()) return false;
                    e.items[i].start = std::max(0.f, start);
                    e.items[i].duration = std::max(0.01f, duration);
                    return true;
                });
            }
        }
        if (!bb.hovered) {
            const auto lb = c.ButtonBehavior(c.MakeId(std::format("effects.lane{}", i)), lane);
            if (lb.clicked) Select(host, i);
        }
    }

    void Select(game_production::SceneViewHost& host, size_t i) {
        selected_ = static_cast<int>(i);
        auto s = std::make_shared<ItemInspect>();
        s->host = &host.host;
        s->ref = ref_;
        s->index = i;
        host.host.Inspect(ItemInspectable(std::move(s)));
    }

    // --- 足す・作る -------------------------------------------------------------------------------------------

    // ＋ 材料 の行: 板・輪・パーティクル。
    static std::vector<w::MenuItem> AddMenuItems() { return {{Tr(L"板 (閃光・魔法陣)")}, {Tr(L"輪っか (衝撃波・光の柱)")}, {Tr(L"パーティクル")}}; }

    void AddItem(game_production::SceneViewHost& host, int which) {
        EffectItem item;
        item.start = RoundTime(time_);
        switch (which) {
            case 0:
                item.kind = ItemKind::Board;
                item.name = TrU8("板");
                break;
            case 1:
                item.kind = ItemKind::Ring;
                item.name = TrU8("輪っか");
                item.facing = effects::Facing::Flat;
                break;
            default:
                item.kind = ItemKind::Particle;
                item.name = TrU8("パーティクル");
                break;
        }
        size_t index = 0;
        if (Edit(TrU8("材料を足す"), 0, [&](Effect& e) {
                e.items.push_back(item);
                index = e.items.size() - 1;
                return true;
            })) {
            Load(host);
            Select(host, index);
        }
    }

    // 新しいファイル Assets/Effects/<物の名前>.rmeffect (見本から) を、部品の「エフェクト」に入れる (Undo の 1 件。ファイルは残る)。
    void CreateEffect(game_production::SceneViewHost& host, const Target& t, const effects::EffectPreset& preset) {
        const fs::path dir = host.host.GetProject().AssetsDir() / L"Effects";
        std::error_code ec;
        fs::create_directories(dir, ec);
        std::wstring base = Utf8ToWide(t.name.empty() ? std::string("Effect") : t.name);
        for (wchar_t& ch : base) {
            if (ch < 32 || std::wstring_view(L"\\/:*?\"<>|").find(ch) != std::wstring_view::npos) ch = L'_';
        }
        fs::path file;
        for (int n = 1; n < 1000; ++n) {
            file = dir / ((n == 1 ? base : std::format(L"{} {}", base, n)) + Utf8ToWide(effects::kEffectExtension));
            if (!fs::exists(file, ec)) break;
        }
        std::string err;
        if (!platform::WriteFileAtomic(file, effects::WriteEffect(Made(preset)), &err)) {
            log::Error("エフェクトを作れません ({}): {}", PathToUtf8(file.wstring()), err);
            return;
        }
        const AssetRef ref = host.host.AssetOf(file);
        if (ref.Empty()) {
            log::Warn("エフェクトを作りましたが、アセットとして読めません: {}", PathToUtf8(file.wstring()));
            return;
        }
        const reflect::TypeDesc& type = reflect::TypeOf<EffectSource>();
        for (size_t i = 0; i < type.fields.size(); ++i) {
            if (std::string_view(type.fields[i].name) != "effect") continue;
            host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{i}, json::Value(std::string()), json::Value(ref.guid),
                                                                               host.component(t.entity, type.name), "エフェクトを作る", 0),
                                     false);
        }
        log::Info("エフェクトを作りました: {}", PathToUtf8(file.wstring()));
    }

    // メニュー: タブのクリップなしで、すべての上に描く。選んだものを覚えるだけで、Draw が次のフレームでそれをする。
    void Menus(ui::Context& c) {
        if (!createMenu_.open && !addMenu_.open) return;
        c.AddOverlay([this, &c] {
            const bool was = c.InputEnabled();
            c.SetInputEnabled(true);
            if (createMenu_.open) {
                std::vector<w::MenuItem> items;
                for (const effects::EffectPreset& p : effects::EffectPresets()) items.push_back({Utf8ToWide(TrU8(p.title))});
                if (const int chosen = w::MenuPopup(c, createMenu_, items, 240); chosen >= 0) chosenCreate_ = chosen;
            }
            if (addMenu_.open) {
                if (const int chosen = w::MenuPopup(c, addMenu_, AddMenuItems(), 240); chosen >= 0) chosenAdd_ = chosen;
            }
            c.SetInputEnabled(was);
            if (chosenCreate_ >= 0 || chosenAdd_ >= 0) c.RequestRedraw();
        });
    }

    editor::SoftwareHost* host_ = nullptr;
    AssetRef ref_;
    std::string bytes_;
    std::string loadError_;
    std::shared_ptr<const Effect> effect_;
    int selected_ = -1;
    // プレビューの時計。
    float time_ = 0;
    uint32_t round_ = 0;
    bool playing_ = true;
    std::optional<float> scrubTo_;
    double drawnAt_ = -1;
    uint64_t generation_ = 0;
    EffectInstance instance_;
    EffectAssets assets_;
    space3d::Preview3D preview_;
    std::set<std::string> told_;
    // 帯のドラッグ。
    float viewLength_ = 2;
    bool dragging_ = false;
    uint64_t gesture_ = 0;
    float dragX_ = 0;
    std::array<float, 2> dragFrom_{};
    int dragEdge_ = 0;
    // メニュー。
    w::Popup createMenu_, addMenu_;
    int chosenCreate_ = -1, chosenAdd_ = -1;
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateEffectTab() { return std::make_unique<EffectTab>(); }

}  // namespace rm::game_x_effects
