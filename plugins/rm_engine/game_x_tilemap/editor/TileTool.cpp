#include "rm_engine/game_x_tilemap/editor/TileTool.h"

#include "base/Log.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/Theme.h"
#include "rm_engine/game_x_tilemap/editor/TileBrush.h"
#include "rm_engine/game_x_tilemap/editor/TileEdit.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/space2d/runtime/Atlas.h"
#include "rm_engine/tilemap/runtime/TileAuto.h"
#include "rm_engine/tilemap/runtime/TileGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>

namespace rm::game_x_tilemap {

namespace {

namespace theme = editor::theme;
namespace w = editor::w;
using game_x_2d::SceneTool2DButton;
using game_x_2d::SceneTool2DFrame;
using tilemap::Cell;

enum Mode { kPen = 0, kRect = 1, kFill = 2, kEraser = 3, kPicker = 4, kRandom = 5, kPreview = 6 };
enum class Action { Paint, Erase, Rect, EraseRect, Fill, Pick };

constexpr size_t kMaxGhostCells = 4096;  // 置く前の絵を描くマスの数の上限 (それより大きい四角は枠だけ)
constexpr uint32_t kRandomSeed = 0x7A11;

const std::array<SceneTool2DButton, 7> kButtons{{
    {w::Icon::Brush, editor::TrKey(L"筆 (B): クリック・ドラッグで、パネル「タイル」で選んだタイルや種類を塗る。Shift を押しながらで消す・Alt でスポイト。X / Y で反転・Z で回す"), ui::Key::B},
    {w::Icon::TileRect, editor::TrKey(L"四角 (U): ドラッグした四角を、選んだタイルで敷き詰める。Shift を押しながらで枠だけ"), ui::Key::U},
    {w::Icon::Fill, editor::TrKey(L"塗りつぶし (G): 同じタイル (オートタイルは同じ種類) でつながったマスを塗る。Shift を押しながらで消す"), ui::Key::G},
    {w::Icon::Eraser, editor::TrKey(L"消しゴム: クリック・ドラッグでマスを空にする"), ui::Key::None},
    {w::Icon::Picker, editor::TrKey(L"スポイト (I): マスのタイルを取る。ドラッグして四角に取るとスタンプ"), ui::Key::I},
    {w::Icon::Dice, editor::TrKey(L"ランダム: パレットで選んだタイルから、重みで 1 つずつ選んで塗る (入り切り)"), ui::Key::None, true},
    {w::Icon::Play, editor::TrKey(L"動かして見る: 止まっている間も、動くタイルを動かす (入り切り)"), ui::Key::None, true},
}};

space2d::ScreenRect ScreenOf(const ui::Rect& r) { return {r.x, r.y, r.w, r.h}; }

// 塗る物: スタンプ・ランダム (選んだタイルから)・オートタイルの種類。
struct Source {
    tilemap::Stamp stamp;
    std::vector<std::pair<tilemap::TileValue, float>> random;  // 空でなければランダム
    int autoSet = 0, autoKind = 0;                             // autoKind != 0: オートタイル
    bool Empty() const { return autoKind == 0 && random.empty() && stamp.Empty(); }
};

// パネル「タイル」で選んでいる物 (`set`: 層のタイルセット)。
Source SourceOf(const std::string& tileset, const tilemap::Tileset* set) {
    const TileBrush& brush = Brush();
    Source s;
    if (brush.state.autoKind != 0 && brush.state.tileset == tileset && set && tilemap::FindAutoSet(*set, brush.state.autoSet)) {
        s.autoSet = brush.state.autoSet;
        s.autoKind = brush.state.autoKind;
        return s;
    }
    s.stamp = brush.Current(tileset);
    if (brush.state.random && !s.stamp.Empty()) {
        for (const tilemap::TileValue v : s.stamp.tiles) {
            if (tilemap::IsEmpty(v)) continue;
            float weight = 1;
            if (set) weight = tilemap::TileOrDefault(*set, tilemap::SourceOf(v), tilemap::ColumnOf(v), tilemap::RowOf(v)).weight;
            s.random.push_back({v, weight});
        }
    }
    return s;
}

class TileTool final : public game_x_2d::SceneTool2D {
public:
    bool Available(const game_production::SceneViewHost& host) const override { return TargetLayer(host) != 0; }
    bool WorksWhilePlaying() const override { return true; }  // 遊びながら置く (■ で消える)
    bool AnimatesPreview() const override { return Brush().state.preview; }
    std::optional<int> Requested() override {
        if (!Brush().wantPen) return std::nullopt;
        Brush().wantPen = false;
        return kPen;
    }
    std::span<const SceneTool2DButton> Buttons() const override { return kButtons; }
    bool Busy() const override { return drag_; }
    bool IsOn(int button) const override { return (button == kRandom && Brush().state.random) || (button == kPreview && Brush().state.preview); }
    void Toggle(int button) override {
        if (button == kRandom) Brush().state.random = !Brush().state.random;
        if (button == kPreview) Brush().state.preview = !Brush().state.preview;
    }

    void Input(const SceneTool2DFrame& f, int mode) override {
        game_production::SceneViewHost& host = f.host;
        const ui::Input& in = f.c.In();
        if (!Locate(f)) {
            if (drag_) Cancel(host);
            return;
        }
        if (drag_ && host.playing != playing_) {  // (ドラッグの途中で ■ / ▶: 書き先が変わった)
            // 編集するシーンに書いていた (▶): 書いた区画を始めに戻す (Undo にも未保存にも無い変更を残さない。憲法 7)。
            // Play のコピーに書いていた (■): コピーはもう無い (書き先は編集するシーンを指すので、戻さない)。
            if (playing_) Reset();
            else Cancel(host);
            return;
        }
        if (!drag_) {
            if (f.hovered && f.c.Focused() == 0 && !in.ctrl) TurnKeys(f);
            if (f.hovered && f.c.MousePressed()) Begin(f, mode, in.shift, in.alt);
            return;
        }
        if (history_ != std::pair{host.host.History().UndoCount(), host.host.History().RedoCount()}) {
            Abandon();  // (ボタンを押したまま Ctrl+Z した)
            return;
        }
        if (f.c.KeyPressed(ui::Key::Escape)) {
            Cancel(host);
            return;
        }
        if (!in.down[0]) {
            End(f);
            return;
        }
        if (action_ == Action::Paint || action_ == Action::Erase) Stroke(last_, hover_);
        last_ = hover_;
        f.c.RequestRedraw();
    }

    void Draw(const SceneTool2DFrame& f, int mode, std::vector<space2d::SpriteDraw>& sprites, std::vector<space2d::Line2D>& lines) override {
        if (!located_ || layerEntity_ != TargetLayer(f.host)) return;
        const ui::Input& in = f.c.In();
        const Action action = drag_ ? action_ : ActionOf(mode, in.shift, in.alt);
        const TileLayer* layer = LayerOf(f.host.scene, layerEntity_);
        if (!layer) return;
        const tilemap::Tileset* set = reader_.Get(f.host.host, layer->tileset, f.c.Time());
        const Source source = SourceOf(layer->tileset.guid, set);
        Cell a = hover_, b = hover_;
        if (action == Action::Paint && source.autoKind == 0 && source.random.empty() && !source.stamp.Empty()) {
            b = {hover_.x + source.stamp.width - 1, hover_.y - source.stamp.height + 1};
        } else if (drag_ && (action == Action::Rect || action == Action::EraseRect || action == Action::Pick)) {
            a = start_;
        }
        // 置く前の絵 (半透明): 筆・四角・塗りつぶし (塗りつぶしは押す前のマスに 1 つ)。
        const bool ghost = action == Action::Paint || action == Action::Fill || (action == Action::Rect && drag_);
        if (ghost && set && !source.Empty() && paint::RectCount(a, b) <= static_cast<long long>(kMaxGhostCells)) {
            const int left = std::min(a.x, b.x), top = std::max(a.y, b.y);
            tilemap::AutoTable table = source.autoKind != 0 ? tilemap::AutoTable(*set) : tilemap::AutoTable();
            table.shape = grid_.shape;
            const tilemap::TileValue sample = source.autoKind != 0 ? table.SampleOf(source.autoSet, source.autoKind) : 0;
            for (const Cell& c : paint::RectCells(a, b, action == Action::Rect && rectOutline_)) {
                tilemap::TileValue v = 0;
                if (source.autoKind != 0) {
                    v = sample;
                } else if (!source.random.empty()) {
                    v = tilemap::PickRandom(source.random, c, kRandomSeed);
                } else {
                    v = source.stamp.At(c.x - left, top - c.y);
                }
                if (!tilemap::IsEmpty(v)) Ghost(f, *set, v, c, sprites);
            }
        }
        // マスの枠。四角のマス目は範囲の外周、ほかの形はマスごと (多いときは角の 4 つ)。
        const Color col = action == Action::Erase || action == Action::EraseRect ? theme::Danger : theme::Accent;
        auto outline = [&](const std::vector<Vec2>& local) {
            for (size_t i = 0; i < local.size(); ++i) {
                lines.push_back({space2d::TransformPoint(world_, local[i]), space2d::TransformPoint(world_, local[(i + 1) % local.size()]), col, 1.5f});
            }
        };
        const Cell mn{std::min(a.x, b.x), std::min(a.y, b.y)}, mx{std::max(a.x, b.x), std::max(a.y, b.y)};
        if (grid_.shape == tilemap::GridShape::Square) {
            const Vec2 lo = tilemap::CellMin(mn, grid_.cell), hi = tilemap::CellMax(mx, grid_.cell);
            outline({lo, {hi.x, lo.y}, hi, {lo.x, hi.y}});
        } else if (paint::RectCount(mn, mx) <= 256) {
            for (const Cell& c : paint::RectCells(mn, mx, false)) outline(tilemap::OutlineOf(grid_, c));
        } else {
            for (const Cell& c : {mn, Cell{mx.x, mn.y}, mx, Cell{mn.x, mx.y}}) outline(tilemap::OutlineOf(grid_, c));
        }
    }

    void Cancel(game_production::SceneViewHost& host) override {
        (void)host;
        if (!drag_) return;
        if (const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{}; t.object) {
            auto& layer = *static_cast<TileLayer*>(t.object);
            for (const auto& [key, text] : written_) tilemap::SetChunkCells(layer.chunks, key.first, key.second, tilemap::ChunkCells(before_, key.first, key.second));
        }
        Reset();
    }

private:
    static Action ActionOf(int mode, bool shift, bool alt) {
        if (alt || mode == kPicker) return Action::Pick;
        if (mode == kEraser || (mode == kPen && shift)) return Action::Erase;
        if (mode == kFill) return Action::Fill;
        return mode == kRect ? Action::Rect : Action::Paint;
    }

    // X / Y で反転・Z で 90 度回す: 今の選択 (パレットかスポイト) を向きを変えたスタンプに。
    void TurnKeys(const SceneTool2DFrame& f) {
        const bool x = f.c.KeyPressed(ui::Key::X), y = f.c.KeyPressed(ui::Key::Y), z = f.c.KeyPressed(ui::Key::Z);
        if (!x && !y && !z) return;
        const TileLayer* layer = LayerOf(f.host.scene, layerEntity_);
        if (!layer) return;
        TileBrush& brush = Brush();
        if (brush.state.autoKind != 0 && brush.state.tileset == layer->tileset.guid) return;  // (オートタイルは向きを持たない)
        tilemap::Stamp s = brush.Current(layer->tileset.guid);
        if (s.Empty()) return;
        if (x) s = tilemap::FlipStampX(s);
        if (y) s = tilemap::FlipStampY(s);
        if (z) s = tilemap::RotateStamp(s);
        brush.picked = std::move(s);
        f.c.RequestRedraw();
    }

    // マウスの下のマス (塗る層の中)。層が無い・置けない: false。
    bool Locate(const SceneTool2DFrame& f) {
        located_ = false;
        const int id = drag_ ? layerEntity_ : TargetLayer(f.host);
        const game_x_2d::Placed2D* p = game_x_2d::FindPlaced(f.placed, id);
        if (!p) return false;
        const auto inv = space2d::Inverse(p->world);
        if (!inv) return false;
        grid_ = GridOf(f.host.scene, id);
        world_ = p->world;
        const Vec2 mouse{f.c.In().mouseX, f.c.In().mouseY};
        hover_ = tilemap::CellOfPoint(grid_, space2d::TransformPoint(*inv, space2d::ToWorld(f.camera, ScreenOf(f.view), mouse)));
        layerEntity_ = id;
        located_ = true;
        return true;
    }

    void Begin(const SceneTool2DFrame& f, int mode, bool shift, bool alt) {
        game_production::SceneViewHost& host = f.host;
        // Play 中: 動いているコピーに書く (■ で消える。Undo には積まない)。
        playing_ = host.playing;
        const auto& component = playing_ ? host.playComponent : host.component;
        if (!component) return;
        resolve_ = component(layerEntity_, reflect::TypeOf<TileLayer>().name);
        const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
        if (!t.object) return;
        const auto& layer = *static_cast<const TileLayer*>(t.object);
        if (layer.chunk != tilemap::kChunkSize) {
            log::Warn("タイル: この層の区画の大きさ ({}) は、この版では塗れません", layer.chunk);  // (描き手 TileDraw も 32 x 32 として解くので「描ける」とは言わない)
            return;
        }
        action_ = ActionOf(mode, shift, alt);
        const bool fillErase = action_ == Action::Fill && shift;
        rectOutline_ = mode == kRect && shift;
        const tilemap::Tileset* set = reader_.Get(host.host, layer.tileset, f.c.Time());
        source_ = SourceOf(layer.tileset.guid, set);
        table_ = set ? tilemap::AutoTable(*set) : tilemap::AutoTable();
        table_.shape = grid_.shape;
        if ((action_ == Action::Paint || action_ == Action::Rect || (action_ == Action::Fill && !fillErase)) && source_.Empty()) {
            if (!toldNoTile_) log::Info("タイル: パネル「タイル」のパレットで、塗るタイルを選んでください");
            toldNoTile_ = true;
            return;
        }
        if (source_.autoKind != 0 && action_ != Action::Erase && !fillErase && action_ != Action::Pick && !table_.HasTiles(source_.autoSet, source_.autoKind)) {
            log::Warn("タイル: この種類の印の付いたタイルがありません。「タイル」タブの「タイルセット」▸「オートタイル」で印を付けてください");
            return;
        }
        tileset_ = layer.tileset.guid;
        before_ = layer.chunks;
        store_.Load(layer.chunks, layer.chunk);
        touched_.clear();
        written_.clear();
        start_ = last_ = hover_;
        history_ = {host.host.History().UndoCount(), host.host.History().RedoCount()};
        drag_ = true;
        if (action_ == Action::Paint || action_ == Action::Erase) {
            Stroke(hover_, hover_);
        } else if (action_ == Action::Fill) {
            Flood(hover_, fillErase);
            End(f);  // (塗りつぶしは押したときに 1 回)
        }
    }

    // 前のマスから今のマスまで、すき間なく塗る / 消す。
    void Stroke(Cell from, Cell to) {
        const std::vector<Cell> cells = tilemap::LineOf(grid_.shape, from, to);
        bool changed = false;
        if (action_ == Action::Erase) {
            changed = tilemap::EraseWithAuto(store_, cells, table_, touched_);
        } else if (source_.autoKind != 0) {
            changed = tilemap::PaintAuto(store_, cells, source_.autoSet, source_.autoKind, table_, touched_);
        } else if (!source_.random.empty()) {
            changed = PaintRandom(cells);
        } else {
            for (const Cell& c : cells) changed = tilemap::PlaceStamp(store_, c, source_.stamp, touched_) || changed;
        }
        if (changed) Write();
    }

    bool PaintRandom(const std::vector<Cell>& cells) {
        bool changed = false;
        for (const Cell& c : cells) {
            const tilemap::TileValue v = tilemap::PickRandom(source_.random, c, kRandomSeed);
            if (!tilemap::IsEmpty(v) && store_.Set(c, v)) {
                const Cell k = tilemap::ChunkOf(c);
                touched_.insert({k.x, k.y});
                changed = true;
            }
        }
        return changed;
    }

    // `cells` (まとまった所: 四角・塗りつぶし) を塗る。スタンプは左上を `anchor` に合わせて敷き詰める。
    bool PaintArea(const std::vector<Cell>& cells, Cell anchor) {
        if (source_.autoKind != 0) return tilemap::PaintAuto(store_, cells, source_.autoSet, source_.autoKind, table_, touched_);
        if (!source_.random.empty()) return PaintRandom(cells);
        bool changed = false;
        for (const Cell& c : cells) {
            const tilemap::TileValue v = source_.stamp.At(c.x - anchor.x, anchor.y - c.y);
            if (!tilemap::IsEmpty(v) && store_.Set(c, v)) {
                const Cell k = tilemap::ChunkOf(c);
                touched_.insert({k.x, k.y});
                changed = true;
            }
        }
        return changed;
    }

    // 塗りつぶし: 同じ値 (オートタイルのタイルは同じ組の同じ種類) でつながったマス。空のマスは、今ある区画の
    // 範囲 + 1 区画の中だけ (果てしない空を塗らない)。
    void Flood(Cell start, bool erase) {
        const tilemap::TileValue was = store_.Get(start);
        Cell lo = tilemap::ChunkOf(start), hi = lo;
        for (const auto& [key, chunk] : store_.Chunks()) {
            lo = {std::min(lo.x, key.second), std::min(lo.y, key.first)};
            hi = {std::max(hi.x, key.second), std::max(hi.y, key.first)};
        }
        const Cell mn{(lo.x - 1) * tilemap::kChunkSize, (lo.y - 1) * tilemap::kChunkSize};
        const Cell mx{(hi.x + 2) * tilemap::kChunkSize - 1, (hi.y + 2) * tilemap::kChunkSize - 1};
        const tilemap::AutoTable::Info* kind = table_.InfoOf(was);
        auto same = [&](Cell c) {
            const tilemap::TileValue v = store_.Get(c);
            if (!kind || kind->kind == 0) return v == was;
            const tilemap::AutoTable::Info* other = table_.InfoOf(v);
            return other && other->set == kind->set && other->kind == kind->kind;
        };
        bool over = false;
        const std::vector<Cell> cells = paint::FloodCells(start, mn, mx, same, [this](Cell c) { return tilemap::EdgeNeighbors(grid_.shape, c); }, &over);
        if (over) {
            log::Warn("タイル: 塗りつぶす所が大きすぎるので塗りませんでした ({} マスより多い)", paint::kMaxPaintCells);
            return;
        }
        if (cells.empty()) return;
        const bool changed = erase ? tilemap::EraseWithAuto(store_, cells, table_, touched_) : PaintArea(cells, start);
        if (changed) Write();
    }

    // 触った区画の文字を層に書く (インスペクター・描く物がすぐ付いてくる)。
    void Write() {
        const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{};
        if (!t.object) return;
        auto& layer = *static_cast<TileLayer*>(t.object);
        for (const Cell& k : tilemap::ChunksOf(touched_)) {
            std::string text = store_.Encode(k);
            written_[{k.x, k.y}] = text;
            tilemap::SetChunkCells(layer.chunks, k.x, k.y, std::move(text));
        }
    }

    void End(const SceneTool2DFrame& f) {
        if (action_ == Action::Rect || action_ == Action::EraseRect) {
            const std::vector<Cell> cells = paint::RectCells(start_, hover_, rectOutline_);
            if (cells.empty()) {
                log::Warn("タイル: 四角が大きすぎるので塗りませんでした ({} マスより多い)", paint::kMaxPaintCells);
            } else if (PaintArea(cells, {std::min(start_.x, hover_.x), std::max(start_.y, hover_.y)})) {
                Write();
            }
        }
        if (action_ == Action::Pick) {
            Pick();
            Reset();
            return;
        }
        std::vector<ChunkChange> changes;
        for (const auto& [key, text] : written_) {
            std::string before = tilemap::ChunkCells(before_, key.first, key.second);
            if (before != text) changes.push_back({key.first, key.second, std::move(before), text});
        }
        if (!changes.empty() && playing_) {
            if (!toldPlaying_) log::Info("タイル: Play 中に置いたタイルは、■ で止めると消えます");
            toldPlaying_ = true;
        } else if (!changes.empty()) {
            const char* label = action_ == Action::Erase || action_ == Action::EraseRect ? "タイルを消す"
                                : action_ == Action::Rect ? "タイルを四角に塗る"
                                : action_ == Action::Fill ? "タイルを塗りつぶす"
                                                          : "タイルを塗る";
            f.host.host.History().Push(std::make_unique<TileEditCommand>(resolve_, std::move(changes), label));  // (もう反映済み)
        }
        Reset();
    }

    void Pick() {
        TileBrush& brush = Brush();
        tilemap::Stamp picked = tilemap::PickStamp(store_, start_, hover_);
        const bool any = std::any_of(picked.tiles.begin(), picked.tiles.end(), [](tilemap::TileValue v) { return !tilemap::IsEmpty(v); });
        if (!any) return;
        brush.picked = std::move(picked);
        brush.state.tileset = tileset_;
        brush.state.autoKind = 0;  // (取ったタイルをそのまま塗る)
        const tilemap::TileValue first = brush.picked.At(0, 0);
        if (brush.picked.width == 1 && brush.picked.height == 1 && tilemap::FlipsOf(first) == 0) {  // (1 つならパレットの選択もそれに)
            brush.picked = {};
            brush.state.source = tilemap::SourceOf(first);
            brush.state.column = tilemap::ColumnOf(first);
            brush.state.row = tilemap::RowOf(first);
            brush.state.width = brush.state.height = 1;
        }
    }

    // 履歴が動いたあとでドラッグをやめる: 自分が書いたままの区画だけを、始めの文字に戻す。何も積まない。
    void Abandon() {
        if (const reflect::EditTarget t = resolve_ ? resolve_() : reflect::EditTarget{}; t.object) {
            auto& layer = *static_cast<TileLayer*>(t.object);
            for (const auto& [key, text] : written_) {
                if (tilemap::ChunkCells(layer.chunks, key.first, key.second) == text) {
                    tilemap::SetChunkCells(layer.chunks, key.first, key.second, tilemap::ChunkCells(before_, key.first, key.second));
                }
            }
        }
        log::Info("ドラッグ中に元に戻す / やり直しがあったので、タイルを塗るのをやめました");
        Reset();
    }

    void Reset() {
        drag_ = false;
        resolve_ = {};
        before_.clear();
        touched_.clear();
        written_.clear();
        store_.Clear();
    }

    // タイル `v` をマス `c` に半透明で (置く前の絵)。反転・回転のビットも見せる。
    void Ghost(const SceneTool2DFrame& f, const tilemap::Tileset& set, tilemap::TileValue v, Cell c, std::vector<space2d::SpriteDraw>& out) {
        const tilemap::TileSource* src = tilemap::FindSource(set, tilemap::SourceOf(v));
        const game_x_2d::Image2D* img = src ? f.images(src->image) : nullptr;
        if (!img || !img->bitmap) return;
        const ui::Rect from = TileBitmapRect(*img, *src, tilemap::ColumnOf(v), tilemap::RowOf(v));
        if (from.w <= 0 || from.h <= 0) return;
        space2d::SpriteDraw d;
        d.image = img->bitmap;
        d.part = {static_cast<uint32_t>(std::lround(from.x)), static_cast<uint32_t>(std::lround(from.y)),
                  std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(from.w))), std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(from.h)))};
        // 向き: 斜め (x と y の入れ替え) は回転と反転で表す (画像の向き: 斜め → 左右 → 上下)。
        float turn = 0;
        bool fx = (v & tilemap::kFlipX) != 0, fy = (v & tilemap::kFlipY) != 0;
        if (v & tilemap::kFlipDiagonal) {
            turn = -90;  // (画面で時計回り = 平面で -90 度)
            const bool wasX = fx;
            fx = fy;
            fy = !wasX;
        }
        Vec2 center = tilemap::CenterOf(grid_, c), size = grid_.cell;
        if (src->tall && src->tileWidth > 0) {  // 背の高い絵: 下をそろえる
            const float h = size.x * static_cast<float>(src->tileHeight) / static_cast<float>(src->tileWidth);
            center.y += (h - size.y) * 0.5f;
            size.y = h;
        }
        d.world = world_ * space2d::Translation(center) * space2d::Rotation(turn);
        d.size = size;
        d.flipX = fx;
        d.flipY = fy;
        d.color = {1, 1, 1, 0.6f};
        d.crisp = src->crisp || img->sharp;
        out.push_back(d);
    }

    // マウスの下
    bool located_ = false;
    int layerEntity_ = 0;
    Cell hover_;
    tilemap::GridGeometry grid_;
    space2d::Mat3 world_;
    // ドラッグ
    bool drag_ = false;
    bool playing_ = false, toldPlaying_ = false;
    Action action_ = Action::Paint;
    bool rectOutline_ = false;
    Cell start_, last_;
    Source source_;
    tilemap::AutoTable table_;
    std::string tileset_;
    std::function<reflect::EditTarget()> resolve_;
    std::vector<tilemap::TileChunk> before_;
    tilemap::TileStore store_;
    tilemap::ChunkSet touched_;
    std::map<std::pair<int, int>, std::string> written_;  // 区画ごとに、最後に書いた文字
    std::pair<size_t, size_t> history_{0, 0};
    bool toldNoTile_ = false;
    TilesetReader reader_;
};

}  // namespace

std::unique_ptr<game_x_2d::SceneTool2D> CreateTileTool() { return std::make_unique<TileTool>(); }

}  // namespace rm::game_x_tilemap
