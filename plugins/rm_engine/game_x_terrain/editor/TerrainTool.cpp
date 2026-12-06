#include "rm_engine/game_x_terrain/editor/TerrainTool.h"

#include "base/Log.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_terrain/editor/TerrainEdit.h"
#include "rm_engine/terrain/runtime/Brush.h"

#include <cmath>
#include <map>
#include <numbers>
#include <optional>

namespace rm::game_x_terrain {

namespace {

namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using game_production::SceneViewHost;
using terrain::BrushTool;

constexpr int kRingSegments = 48;

// Undo の名前 (反対 = Shift)。
const char* StrokeLabel(BrushTool tool, bool invert) {
    switch (tool) {
        case BrushTool::Raise: return invert ? "地形を下げる" : "地形を上げる";
        case BrushTool::Lower: return invert ? "地形を上げる" : "地形を下げる";
        case BrushTool::Smooth: return "地形をならす";
        case BrushTool::Flatten: return "地形を平らにする";
        case BrushTool::Hole: return invert ? "地形の穴をふさぐ" : "地形に穴をあける";
        case BrushTool::Paint: return invert ? "地形の層を薄くする" : "地形を塗る";
        case BrushTool::Foliage: return invert ? "地形の草木を減らす" : "地形に草木を塗る";
        case BrushTool::Plant: return invert ? "地形の草木を消す" : "地形に草木を置く";
    }
    return "地形の筆";
}

class TerrainTool final : public game_x_3d::SceneTool {
public:
    bool Active(const SceneViewHost& host) const override {
        if (host.playing || host.game || Editing().tool < 0 || Editing().tool >= terrain::kBrushTools) return false;
        const auto target = FindTarget(host.scene, host.selection);
        return target && !target->asset.Empty();
    }

    void Input(const game_x_3d::SceneToolFrame& f) override {
        ring_.clear();
        SceneViewHost& host = f.host;
        const auto target = FindTarget(host.scene, host.selection);
        if (!target || target->asset.Empty()) {
            Cancel(host);
            return;
        }
        StoredTerrain* s = EditTerrain(host.host, target->asset, f.c.Time(), false);
        if (stroke_) {
            if (!s || stroke_->asset.guid != target->asset.guid) {
                Cancel(host);  // (選んだ地形が変わった)
            } else if (s->loads != stroke_->loads) {
                stroke_.reset();  // (外で変わって読み直した: 区画はもう新しい中身。戻す物は無い)
                log::Info("地形のファイルが変わったので、筆をやめました");
            } else if (host.host.History().Changes() != stroke_->history) {
                Restore(host, true);
                log::Info("筆の途中で元に戻す / やり直しがあったので、筆をやめました");
            }
        }
        const space3d::Mat4* world = f.world ? f.world(target->entity) : nullptr;
        if (!s || !s->editable || !world) {
            Cancel(host);
            return;
        }
        const Vec3 origin{world->m[3][0], world->m[3][1], world->m[3][2]};
        // マウスの下の地形 (地形の角から)。帯やボタンの上では出さない (押している間は出す)。
        std::optional<terrain::TerrainHit> hit;
        if (f.ray && (f.hovered || stroke_)) {
            const Vec3 local{f.ray->origin.x - origin.x, f.ray->origin.y - origin.y, f.ray->origin.z - origin.z};
            hit = terrain::Raycast(s->data, local, f.ray->dir);
        }
        if (f.escape) {
            if (stroke_) {
                Cancel(host);
            } else {
                Leave(host);
            }
            return;
        }
        const BrushTool tool = static_cast<BrushTool>(Editing().tool);
        if (f.pressed && hit) {
            if (tool == BrushTool::Flatten && f.ctrl) {  // 高さを拾う
                Editing().settings.flatHeight = hit->point.y;
                log::Info("平らにする高さ: {:.2f} m", hit->point.y);
            } else {
                Begin(host, *s, target->asset, tool, f.shift, {hit->point.x, hit->point.z});
                // (Begin の中の読み直しが失敗すると、置き場は地形の中身を空にする: 下の輪が空の区画を読まないよう、このフレームはここまで。2026-12-04)
                if (s->data.chunks.empty()) return;
            }
        }
        if (stroke_ && f.held && hit && !f.pressed) {  // (押したフレームは Begin の判子だけ)
            const float spacing = std::max(stroke_->brush.radius * terrain::kStampSpacing, s->data.size.cell * 0.5f);
            Stamp(*s, stroke_->path.Move({hit->point.x, hit->point.z}, f.dt, spacing));
        }
        if (stroke_ && f.held) f.c.RequestAnimation();  // (止めている間も判子を押す)
        if (stroke_ && !f.held) Finish(host, *s);
        if (hit) MakeRing(s->data, origin, *hit);
    }

    void Lines(const game_x_3d::SceneToolFrame& f, std::vector<space3d::LineVertex>& out) override {
        (void)f;
        out.insert(out.end(), ring_.begin(), ring_.end());
    }

    std::wstring Hint(const SceneViewHost& host) const override {
        (void)host;
        switch (static_cast<BrushTool>(Editing().tool)) {
            case BrushTool::Raise: return Tr(L"地形: 上げる ・ 左ドラッグで盛る (Shift: 下げる) ・ Esc: やめる");
            case BrushTool::Lower: return Tr(L"地形: 下げる ・ 左ドラッグで削る (Shift: 上げる) ・ Esc: やめる");
            case BrushTool::Smooth: return Tr(L"地形: ならす ・ 左ドラッグでなめらかに ・ Esc: やめる");
            case BrushTool::Flatten:
                return TrF(L"地形: 平ら ({:.2f} m へ) ・ Ctrl + クリック: 高さを拾う ・ Esc: やめる", Editing().settings.flatHeight);
            case BrushTool::Hole: return Tr(L"地形: 穴 ・ 左ドラッグで穴をあける (Shift: ふさぐ) ・ Esc: やめる");
            case BrushTool::Paint: {
                const auto target = FindTarget(host.scene, host.selection);
                const StoredTerrain* s = target && !target->asset.Empty() ? Terrains().Loaded(target->asset) : nullptr;
                const terrain::TerrainLayer* layer = s ? PaintLayer(s->data) : nullptr;
                return TrF(L"地形: 塗る (「{}」) ・ 左ドラッグで塗る (Shift: 薄くする) ・ Esc: やめる", layer ? LayerName(*layer) : std::wstring{});
            }
            case BrushTool::Foliage:
            case BrushTool::Plant: {
                const auto target = FindTarget(host.scene, host.selection);
                const StoredTerrain* s = target && !target->asset.Empty() ? Terrains().Loaded(target->asset) : nullptr;
                const terrain::TerrainFoliage* fo = s ? PaintFoliage(s->data) : nullptr;
                const std::wstring name = fo ? FoliageName(host.host, *fo) : Tr(L"(草木がありません)");
                if (static_cast<BrushTool>(Editing().tool) == BrushTool::Foliage) {
                    return TrF(L"地形: 草木 (「{}」) ・ 左ドラッグで濃く塗る (Shift: 薄くする) ・ Esc: やめる", name);
                }
                return TrF(L"地形: 1 本ずつ (「{}」) ・ 左ドラッグで置く (Shift: 消す) ・ Esc: やめる", name);
            }
        }
        return {};
    }

    bool Busy() const override { return stroke_.has_value(); }
    void Cancel(SceneViewHost& host) override {
        if (stroke_) Restore(host, false);
    }
    void Leave(SceneViewHost& host) override {
        Cancel(host);
        Editing().tool = -1;
        ring_.clear();
    }

private:
    // 押してから離すまで。
    struct Stroke {
        AssetRef asset;
        uint64_t loads = 0;       // 始めたときの置き場の地形の中身 (読み直されたらやめる)
        uint64_t history = 0;     // 始めたときの履歴 (UndoHistory::Changes。動いたらやめる)
        BrushTool tool = BrushTool::Raise;
        bool invert = false;
        terrain::BrushSettings brush;  // (押したときの設定のまま)
        terrain::StrokePath path;
        terrain::StampCarry carry;     // 丸めて書けなかった分 (弱い筆・小さい筆でも、押し続ければ効く)
        std::map<int, std::shared_ptr<const terrain::TerrainChunk>> before;  // 区画の番号 -> 筆の前の写し
        std::map<int, uint64_t> mine;                                        // ... -> 筆が最後に作った写しの版
    };

    void Begin(SceneViewHost& host, StoredTerrain& s, const AssetRef& asset, BrushTool tool, bool invert, Vec2 at) {
        // (始める前に、今の中身と同じか確かめる: 外で変わっていれば読み直してから)
        const uint64_t loads = s.loads;
        StoredTerrain* fresh = EditTerrain(host.host, asset, Terrains().Now(), true);
        if (fresh != &s || !fresh->editable || fresh->loads != loads) return;
        terrain::BrushSettings brush = Editing().Brush();
        if (tool == BrushTool::Paint) {  // 塗る層 (選んだ層が無い地形: 1 つ目の層)
            const terrain::TerrainLayer* layer = PaintLayer(s.data);
            if (!layer) return;
            brush.layer = layer->id;
        }
        if (tool == BrushTool::Foliage || tool == BrushTool::Plant) {  // 草木 (選んだ草木が無い地形: 1 つ目)
            const terrain::TerrainFoliage* fo = PaintFoliage(s.data);
            if (!fo) {
                log::Warn("この地形には草木がありません。「地形」タブの「草木」で種類を足してから塗ります");
                return;
            }
            brush.foliage = fo->id;
            if (const auto kind = ReadKind(host.host, fo->kind)) {  // (間隔・大きさ・向きは種類のもの)
                brush.spacing = kind->spacing;
                brush.scaleMin = kind->scaleMin;
                brush.scaleMax = kind->scaleMax;
                brush.randomYaw = kind->randomYaw;
            }
        }
        stroke_.emplace();
        stroke_->asset = asset;
        stroke_->loads = s.loads;
        stroke_->history = host.host.History().Changes();
        stroke_->tool = tool;
        stroke_->invert = invert;
        stroke_->brush = brush;
        Stamp(s, stroke_->path.Begin(at));
    }

    void Stamp(StoredTerrain& s, const std::vector<Vec2>& stamps) {
        for (const Vec2& p : stamps) {
            for (terrain::ChunkSwap& sw : terrain::ApplyStamp(s.data, stroke_->tool, stroke_->brush, stroke_->invert, p, &stroke_->carry)) {
                stroke_->before.try_emplace(sw.index, std::move(sw.before));
                stroke_->mine[sw.index] = s.data.chunks[static_cast<size_t>(sw.index)]->version;
            }
        }
    }

    // 離した: 触った区画の前と後を Undo の 1 件にして積み、アセットに書く。
    void Finish(SceneViewHost& host, StoredTerrain& s) {
        Stroke done = std::move(*stroke_);
        stroke_.reset();
        std::vector<ChunkChange> changes;
        for (const auto& [index, before] : done.before) {
            const auto& now = s.data.chunks[static_cast<size_t>(index)];
            if (now == before) continue;
            ChunkChange c{index, terrain::PackChunk(*before, s.data.size), terrain::PackChunk(*now, s.data.size)};
            if (c.before == c.after) continue;  // (上げて下げて元どおり)
            changes.push_back(std::move(c));
        }
        if (changes.empty()) return;
        WriteTerrain(host.host, done.asset, s);
        host.host.History().Push(std::make_unique<TerrainStrokeCommand>(host.host, done.asset, StrokeLabel(done.tool, done.invert), s.data.size, std::move(changes)),
                                 true);  // (筆の間にもう変えてある)
    }

    // 筆をやめる: 筆が書いた区画 (その後ほかの何かが替えていない物) を筆の前に戻す。何も積まない。`write`: 履歴が動いた
    // (Undo / Redo がアセットに書いた中身に筆の途中の区画が入っている): 戻した中身を書き直す。
    void Restore(SceneViewHost& host, bool write) {
        Stroke done = std::move(*stroke_);
        stroke_.reset();
        StoredTerrain* s = EditTerrain(host.host, done.asset, Terrains().Now(), false);
        if (!s || s->loads != done.loads) return;
        bool restored = false;
        for (const auto& [index, before] : done.before) {
            auto& slot = s->data.chunks[static_cast<size_t>(index)];
            const auto it = done.mine.find(index);
            if (it == done.mine.end() || slot->version != it->second) continue;
            slot = before;
            restored = true;
        }
        if (write && restored) WriteTerrain(host.host, done.asset, *s);
    }

    // 筆の輪: 半径の円と、強さの分だけ内側の円 (地面に沿って、少し浮かせる)。
    void MakeRing(const terrain::TerrainData& t, Vec3 origin, const terrain::TerrainHit& hit) {
        const terrain::BrushSettings b = stroke_ ? stroke_->brush : Editing().Brush();
        const float lift = std::max(0.05f, t.size.cell * 0.05f);
        auto circle = [&](float radius, Color color) {
            if (!(radius > 0.01f)) return;
            Vec3 prev{};
            for (int i = 0; i <= kRingSegments; ++i) {
                const float a = static_cast<float>(i) / kRingSegments * 2.f * std::numbers::pi_v<float>;
                const float x = hit.point.x + std::cos(a) * radius, z = hit.point.z + std::sin(a) * radius;
                const float y = terrain::HeightAt(t, x, z).value_or(hit.point.y);
                const Vec3 p{origin.x + x, origin.y + y + lift, origin.z + z};
                if (i > 0) {
                    ring_.push_back({prev, color});
                    ring_.push_back({p, color});
                }
                prev = p;
            }
        };
        circle(b.radius, theme::SceneBrush());
        circle(b.radius * std::clamp(b.strength, 0.f, 1.f), theme::SceneBrushInner());
    }

    std::optional<Stroke> stroke_;
    std::vector<space3d::LineVertex> ring_;  // このフレームの筆の輪
};

}  // namespace

std::unique_ptr<game_x_3d::SceneTool> CreateTerrainTool() { return std::make_unique<TerrainTool>(); }

}  // namespace rm::game_x_terrain
