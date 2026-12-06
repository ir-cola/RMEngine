#include "rm_engine/game_x_tilemap/runtime/TileDraw.h"

#include "base/Log.h"
#include "core/paint/Runs.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/space2d/runtime/Atlas.h"
#include "rm_engine/space2d/runtime/View2D.h"
#include "rm_engine/tilemap/runtime/TileAnim.h"
#include "rm_engine/tilemap/runtime/TileGeometry.h"
#include "rm_engine/tilemap/runtime/Tileset.h"

#include <d2d1_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace rm::game_x_tilemap {

namespace {

using game_x_2d::Drawn2D;
using game_x_2d::Placed2D;
using game_x_2d::WorldDraw2DFrame;
using tilemap::Cell;
using tilemap::TileValue;

// 束 1 つ: 区画ごと (四角のマス目) は (区画の y, 区画の x, 絵の元)。奥行きの段ごと (形のある所) は
// (段, kRowBatch, 絵の元)。
using BatchKey = std::tuple<int, int, int>;
constexpr int kRowBatch = INT_MIN;
constexpr int kTallMargin = 8;  // 背の高い絵: 画面の外の下の段の絵も、画面の中へ伸びる

struct Item {
    Cell cell;
    TileValue value = 0;
    bool operator==(const Item&) const = default;
};

struct Batch {
    Microsoft::WRL::ComPtr<ID2D1SpriteBatch> batch;
    // 作ったときのもの (違えば作り直す)。
    std::string cells;
    std::vector<Item> items;  // 段ごとの束の中身
    ID2D1Bitmap* bitmap = nullptr;
    space2d::GridCut cut;
    uint32_t fileW = 0, fileH = 0;
    tilemap::GridGeometry grid;
    Color color;
    int version = 0;  // タイルセットの版
    int step = 1;     // 何マスおきに描いたか (遠くから見るとき)
    bool tall = false;
    bool used = false;
    // 動くタイル: 束の中の番号・マスの値・今見せているコマの値。
    struct Moving {
        UINT32 sprite = 0;
        TileValue value = 0, shown = 0;
    };
    std::vector<Moving> moving;
};

// 区画の文字を広げたもの (クリックで選ぶ・束を作る)。
struct Decoded {
    std::string cells;
    std::vector<TileValue> values;
};

struct LayerCache {
    std::map<BatchKey, Batch> batches;
    std::map<std::pair<int, int>, Decoded> decoded;  // (区画の x, 区画の y)
    bool used = false;
};

struct TilesetCache {
    std::string bytes;
    std::optional<tilemap::Tileset> set;
    bool told = false;
    bool looked = false;
    double lookedAt = 0;
    bool readOnce = false;  // (読めたことを 1 度だけコンソールに)
    int version = 0;        // 中身が変わるたびに増える (束を作り直す)
    tilemap::TileMotion motion;
};

constexpr double kTilesetLookSeconds = 0.25;  // タイルセットの中身を読み直す間 (パネルで切り方を変えるとすぐ付いてくる)

bool SameCut(const space2d::GridCut& a, const space2d::GridCut& b) {
    return a.cellWidth == b.cellWidth && a.cellHeight == b.cellHeight && a.margin == b.margin && a.spacing == b.spacing;
}

// 層の中の平面 (Y が上) を、束の四角の平面 (Y が下: 画像と同じ向き) にする。
const space2d::Mat3 kFlipY{1, 0, 0, -1, 0, 0};

D2D1_MATRIX_3X2_F FlipsAbout(TileValue flips, float cx, float cy) {
    // 斜め (x と y を入れ替える) → 左右 → 上下 の順 (Tiled と同じ)。Direct2D は行ベクトル (p' = p * M)。
    D2D1::Matrix3x2F m = D2D1::Matrix3x2F::Identity();
    if (flips & tilemap::kFlipDiagonal) m = m * D2D1::Matrix3x2F(0, 1, 1, 0, cx - cy, cy - cx);
    if (flips & tilemap::kFlipX) m = m * D2D1::Matrix3x2F::Scale(-1, 1, {cx, cy});
    if (flips & tilemap::kFlipY) m = m * D2D1::Matrix3x2F::Scale(1, -1, {cx, cy});
    return m;
}

class TileDraw final : public game_x_2d::WorldDrawer2D {
public:
    void Collect(const WorldDraw2DFrame& f, std::vector<Drawn2D>& out) override {
        if (f.generation != generation_ || f.dc != dc_) {  // GPU のデバイスが作り直された: 束は捨てる
            generation_ = f.generation;
            dc_ = f.dc;
            dc3_.Reset();
            if (dc_) dc_->QueryInterface(IID_PPV_ARGS(&dc3_));
            for (auto& [id, layer] : layers_) layer.batches.clear();
        }
        for (auto& [id, layer] : layers_) layer.used = false;
        animating_ = false;
        for (const Placed2D& p : f.placed) {
            const TileLayer* layer = LayerOf(f.scene, p.id);
            if (!layer || (f.game && !p.active)) continue;  // オフ: ゲームには出ない
            LayerCache& cache = layers_[p.id];
            cache.used = true;
            DrawLayer(f, p, *layer, cache, out);
        }
        std::erase_if(layers_, [](const auto& kv) { return !kv.second.used; });
    }

    bool Animating() const override { return animating_; }

    bool Bounds(const game_production::Scene& scene, std::span<const Placed2D> placed, int entity, Vec2 (&corners)[4]) override {
        const TileLayer* layer = LayerOf(scene, entity);
        const Placed2D* p = game_x_2d::FindPlaced(placed, entity);
        if (!layer || !p || layer->chunks.empty()) return false;
        const tilemap::GridGeometry grid = GridOf(scene, entity);
        Vec2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
        for (const tilemap::TileChunk& ch : layer->chunks) {
            const Decoded& d = Decode(layers_[entity], ch);
            for (int i = 0; i < tilemap::kChunkCells; ++i) {
                if (tilemap::IsEmpty(d.values[static_cast<size_t>(i)])) continue;
                const Vec2 m = tilemap::CenterOf(grid, tilemap::CellOfIndex({ch.x, ch.y}, i));
                lo = {std::min(lo.x, m.x - grid.cell.x * 0.5f), std::min(lo.y, m.y - grid.cell.y * 0.5f)};
                hi = {std::max(hi.x, m.x + grid.cell.x * 0.5f), std::max(hi.y, m.y + grid.cell.y * 0.5f)};
            }
        }
        if (lo.x > hi.x) return false;
        corners[0] = space2d::TransformPoint(p->world, lo);
        corners[1] = space2d::TransformPoint(p->world, {hi.x, lo.y});
        corners[2] = space2d::TransformPoint(p->world, hi);
        corners[3] = space2d::TransformPoint(p->world, {lo.x, hi.y});
        return true;
    }

    bool Covers(const game_production::Scene& scene, std::span<const Placed2D> placed, int entity, Vec2 world) override {
        const TileLayer* layer = LayerOf(scene, entity);
        const Placed2D* p = game_x_2d::FindPlaced(placed, entity);
        if (!layer || !p) return false;
        const auto inv = space2d::Inverse(p->world);
        if (!inv) return false;
        const Cell cell = tilemap::CellOfPoint(GridOf(scene, entity), space2d::TransformPoint(*inv, world));
        const Cell k = tilemap::ChunkOf(cell);
        for (const tilemap::TileChunk& ch : layer->chunks) {
            if (ch.x != k.x || ch.y != k.y) continue;
            const Decoded& d = Decode(layers_[entity], ch);
            return !tilemap::IsEmpty(d.values[static_cast<size_t>(tilemap::IndexInChunk(cell))]);
        }
        return false;
    }

private:
    // 束を作り直すかを決めるための、今の材料。
    struct Material {
        const game_x_2d::Image2D* img = nullptr;
        const tilemap::TileSource* source = nullptr;
        space2d::GridCut cut;
    };
    // 層 1 つを描く間に変わらない物。
    struct Pass {
        const WorldDraw2DFrame& f;
        const Placed2D& p;
        const tilemap::GridGeometry& grid;
        Color color;
        const TilesetCache& set;
        std::vector<Drawn2D>& out;
    };

    const Decoded& Decode(LayerCache& cache, const tilemap::TileChunk& ch) {
        Decoded& d = cache.decoded[{ch.x, ch.y}];
        if (d.values.empty() || d.cells != ch.cells) {
            d.cells = ch.cells;
            d.values = paint::DecodeRunsU32(ch.cells, tilemap::kChunkCells);
        }
        return d;
    }

    const TilesetCache* TilesetOf(const WorldDraw2DFrame& f, const AssetRef& ref) {
        if (ref.Empty() || !f.asset) return nullptr;
        TilesetCache& t = tilesets_[ref.guid];
        if (t.looked && f.time - t.lookedAt < kTilesetLookSeconds && f.time >= t.lookedAt) return t.set ? &t : nullptr;
        t.looked = true;
        t.lookedAt = f.time;
        const auto bytes = f.asset(ref);
        if (!bytes) {
            if (!t.told) log::Warn("タイルの層: タイルセット ({}) が見つからないので、その層は描きません", ref.guid);
            t.told = true;
            t.set.reset();
            t.bytes.clear();
            ++t.version;
            return nullptr;
        }
        if (*bytes != t.bytes || (!t.set && !t.told)) {
            t.bytes = *bytes;
            std::string err;
            t.set = tilemap::ReadTileset(*bytes, &err);
            if (!t.set && !t.told) log::Warn("タイルの層: タイルセット ({}) を読めません: {}", ref.guid, err);
            if (t.set && !t.readOnce) log::Info("タイルの層: タイルセット ({}) を読みました (絵の元 {} 枚)", ref.guid, t.set->sources.size());
            t.readOnce = t.readOnce || t.set.has_value();
            t.told = !t.set;
            t.motion = t.set ? tilemap::TileMotion(*t.set) : tilemap::TileMotion();
            ++t.version;
        }
        return t.set ? &t : nullptr;
    }

    static std::optional<Material> MaterialOf(const WorldDraw2DFrame& f, const tilemap::Tileset& set, int sourceId) {
        Material m;
        m.source = tilemap::FindSource(set, sourceId);
        m.img = m.source ? f.images(m.source->image) : nullptr;
        if (!m.img || !m.img->bitmap) return std::nullopt;  // (絵が無い・まだ: 描かない)
        m.cut = tilemap::CutOf(*m.source);
        return m;
    }

    static bool Same(const Batch& b, const Material& m, const Pass& pass, int step) {
        return b.batch && b.bitmap == m.img->bitmap && SameCut(b.cut, m.cut) && b.fileW == m.img->width && b.fileH == m.img->height && b.grid == pass.grid &&
               b.color == pass.color && b.version == pass.set.version && b.step == step && b.tall == m.source->tall;
    }

    // 束を今の材料で仕上げ、描く物に足す。
    void Emit(const Pass& pass, Batch& b, const Material& m, int step, const space2d::DrawKey& key) {
        if (!b.moving.empty()) Animate(pass.f, b, *m.img, m.cut, pass.set.motion);
        b.bitmap = m.img->bitmap;
        b.cut = m.cut;
        b.fileW = m.img->width;
        b.fileH = m.img->height;
        b.grid = pass.grid;
        b.color = pass.color;
        b.version = pass.set.version;
        b.step = step;
        b.tall = m.source->tall;
        Drawn2D item;
        item.draw.batch = b.batch.Get();
        item.draw.image = m.img->bitmap;
        item.draw.world = pass.p.world * kFlipY;
        item.draw.crisp = m.source->crisp || m.img->sharp;
        item.key = key;
        item.entity = pass.p.id;
        pass.out.push_back(item);
    }

    void DrawLayer(const WorldDraw2DFrame& f, const Placed2D& p, const TileLayer& layer, LayerCache& cache, std::vector<Drawn2D>& out) {
        for (auto& [key, b] : cache.batches) b.used = false;
        const TilesetCache* cached = TilesetOf(f, layer.tileset);
        const tilemap::Tileset* set = cached ? &*cached->set : nullptr;
        const tilemap::GridGeometry grid = GridOf(f.scene, p.id);
        const bool tall = set && std::any_of(set->sources.begin(), set->sources.end(), [](const tilemap::TileSource& s) { return s.tall; });
        // 形のあるマス目・背の高い絵・Y で並べる層は、奥行きの段ごとに束にして奥から描く。
        const bool byRows = grid.shape != tilemap::GridShape::Square || layer.ySort || tall;
        // 見えているマスの範囲: 画面の 4 隅を層の中へ戻す (回した層でも)。
        std::optional<tilemap::CellRange> visible;
        if (const auto inv = space2d::Inverse(p.world)) {
            const space2d::ScreenRect& v = f.viewport;
            const Vec2 corners[4] = {{v.x, v.y}, {v.x + v.w, v.y}, {v.x, v.y + v.h}, {v.x + v.w, v.y + v.h}};
            Cell lo{INT_MAX, INT_MAX}, hi{INT_MIN, INT_MIN};
            for (const Vec2& s : corners) {
                const Cell c = tilemap::CellOfPoint(grid, space2d::TransformPoint(*inv, space2d::ToWorld(f.camera, v, s)));
                lo = {std::min(lo.x, c.x), std::min(lo.y, c.y)};
                hi = {std::max(hi.x, c.x), std::max(hi.y, c.y)};
            }
            const int pad = tall ? kTallMargin : byRows ? 2 : 0;
            visible = tilemap::CellRange{{lo.x - pad, lo.y - pad}, {hi.x + pad, hi.y + pad}};
        }
        const Color color = p.active || f.game ? layer.color : layer.color.Alpha(layer.color.a * 0.35f);  // オフ: シーンビューでは薄く
        // 遠くから見る (1 マスが 2 DIP より小さい): 何マスかおきの 1 枚を大きく描く (描く数が画面の大きさで決まる)。
        const float cellDip = f.camera.zoom * grid.cell.x * space2d::Length(space2d::TransformDirection(p.world, {1, 0}));
        int step = 1;
        while (!byRows && step < tilemap::kChunkSize && cellDip * static_cast<float>(step) < 2.f) step *= 2;
        if (set && dc3_ && visible) {
            const Pass pass{f, p, grid, color, *cached, out};
            const Cell k0 = tilemap::ChunkOf(visible->min), k1 = tilemap::ChunkOf(visible->max);
            std::map<std::pair<int, int>, std::vector<Item>> rows;  // (段, 絵の元) -> 中身
            for (const tilemap::TileChunk& ch : layer.chunks) {
                if (ch.x < k0.x || ch.x > k1.x || ch.y < k0.y || ch.y > k1.y) continue;
                const Decoded& d = Decode(cache, ch);
                if (byRows) {
                    for (int i = 0; i < tilemap::kChunkCells; ++i) {
                        const TileValue v = d.values[static_cast<size_t>(i)];
                        if (tilemap::IsEmpty(v)) continue;
                        const Cell c = tilemap::CellOfIndex({ch.x, ch.y}, i);
                        if (c.x < visible->min.x || c.x > visible->max.x || c.y < visible->min.y || c.y > visible->max.y) continue;
                        rows[{tilemap::DepthRow(grid.shape, c), tilemap::SourceOf(v)}].push_back({c, v});
                    }
                    continue;
                }
                std::set<int> sources;
                for (const TileValue v : d.values) {
                    if (!tilemap::IsEmpty(v)) sources.insert(tilemap::SourceOf(v));
                }
                for (const int sourceId : sources) {
                    const auto m = MaterialOf(f, *set, sourceId);
                    if (!m) continue;
                    Batch& b = cache.batches[{ch.y, ch.x, sourceId}];
                    b.used = true;
                    if (!(Same(b, *m, pass, step) && b.cells == ch.cells)) {
                        std::vector<Item> items;
                        for (int i = 0; i < tilemap::kChunkCells; ++i) {
                            const TileValue v = d.values[static_cast<size_t>(i)];
                            if (tilemap::IsEmpty(v) || tilemap::SourceOf(v) != sourceId) continue;
                            if (step > 1 && (i % tilemap::kChunkSize % step != 0 || i / tilemap::kChunkSize % step != 0)) continue;
                            items.push_back({tilemap::CellOfIndex({ch.x, ch.y}, i), v});
                        }
                        if (!Build(b, items, *m, pass, step)) continue;
                        b.cells = ch.cells;
                    }
                    Emit(pass, b, *m, step, {p.order, layer.order, p.tree});
                }
            }
            // 段ごと: 上 (奥) の段から。
            for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
                const auto& [key, items] = *it;
                const auto m = MaterialOf(f, *set, key.second);
                if (!m) continue;
                Batch& b = cache.batches[{key.first, kRowBatch, key.second}];
                b.used = true;
                if (!(Same(b, *m, pass, 1) && b.items == items)) {
                    if (!Build(b, items, *m, pass, 1)) continue;
                    b.items = items;
                }
                space2d::DrawKey drawKey{p.order, layer.order, p.tree};
                if (layer.ySort) {  // 段の高さ (マスの真ん中) で、Y で並べる物 (スプライト) と前後する
                    drawKey.ySorted = true;
                    drawKey.y = space2d::TransformPoint(p.world, tilemap::CenterOf(grid, items.front().cell)).y;
                }
                Emit(pass, b, *m, 1, drawKey);
            }
        }
        std::erase_if(cache.batches, [](const auto& kv) { return !kv.second.used; });
        // (区画の文字の写しは、層にもう無い区画のものを捨てる)
        std::erase_if(cache.decoded, [&](const auto& kv) {
            return std::none_of(layer.chunks.begin(), layer.chunks.end(), [&](const tilemap::TileChunk& c) { return c.x == kv.first.first && c.y == kv.first.second; });
        });
    }

    // マスの値 `v` のタイルの、ビットマップの中の四角。切り方の外なら false。
    static bool SourceRect(const game_x_2d::Image2D& img, const space2d::GridCut& cut, TileValue v, D2D1_RECT_U& out) {
        const D2D1_SIZE_U px = img.bitmap->GetPixelSize();
        const uint32_t fileW = img.width > 0 ? img.width : px.width, fileH = img.height > 0 ? img.height : px.height;
        const double kx = fileW > 0 ? static_cast<double>(px.width) / fileW : 1.0, ky = fileH > 0 ? static_cast<double>(px.height) / fileH : 1.0;
        const space2d::PixelRect r = space2d::GridCellOf(fileW, fileH, cut, tilemap::ColumnOf(v), tilemap::RowOf(v));
        if (r.w == 0 || r.h == 0) return false;
        auto at = [](double x) { return static_cast<UINT32>(std::lround(x)); };
        out = {at(r.x * kx), at(r.y * ky), at((r.x + r.w) * kx), at((r.y + r.h) * ky)};
        return true;
    }

    // 束をマスの並びから作り直す。描くマスが無ければ false。
    bool Build(Batch& b, const std::vector<Item>& items, const Material& m, const Pass& pass, int step) {
        if (!b.batch && FAILED(dc3_->CreateSpriteBatch(&b.batch))) {
            b.batch.Reset();
            return false;
        }
        b.batch->Clear();
        b.moving.clear();
        std::vector<D2D1_RECT_F> dest;
        std::vector<D2D1_RECT_U> source;
        std::vector<D2D1_COLOR_F> colors;
        std::vector<D2D1_MATRIX_3X2_F> transforms;
        bool anyFlip = false;
        const Vec2 size = pass.grid.cell;
        const float tallRatio = m.source->tall && m.cut.cellWidth > 0 ? static_cast<float>(m.cut.cellHeight) / static_cast<float>(m.cut.cellWidth) : 0.f;
        for (const Item& it : items) {
            D2D1_RECT_U from{};
            if (!SourceRect(*m.img, m.cut, it.value, from)) continue;  // (切り方の外のタイル: 描かない)
            const Vec2 center = tilemap::CenterOf(pass.grid, it.cell);
            const Vec2 lo{center.x - size.x * 0.5f, center.y - size.y * 0.5f};
            Vec2 hi{center.x + size.x * 0.5f, center.y + size.y * 0.5f};
            if (step > 1) hi = {lo.x + size.x * static_cast<float>(step), lo.y + size.y * static_cast<float>(step)};
            if (tallRatio > 0) hi.y = lo.y + (hi.x - lo.x) * tallRatio;  // 背の高い絵: 縦横を保って下をそろえる
            if (step == 1 && pass.set.motion.Moves(it.value)) b.moving.push_back({static_cast<UINT32>(dest.size()), it.value, it.value});
            dest.push_back(D2D1::RectF(lo.x, -hi.y, hi.x, -lo.y));  // (Y を下に: kFlipY)
            source.push_back(from);
            colors.push_back({pass.color.r, pass.color.g, pass.color.b, pass.color.a});
            const TileValue flips = tilemap::FlipsOf(it.value);
            anyFlip = anyFlip || flips != 0;
            transforms.push_back(FlipsAbout(flips, (lo.x + hi.x) * 0.5f, -(lo.y + hi.y) * 0.5f));
        }
        if (dest.empty()) return false;
        const HRESULT hr = b.batch->AddSprites(static_cast<UINT32>(dest.size()), dest.data(), source.data(), colors.data(),
                                               anyFlip ? transforms.data() : nullptr, sizeof(D2D1_RECT_F), sizeof(D2D1_RECT_U), sizeof(D2D1_COLOR_F),
                                               sizeof(D2D1_MATRIX_3X2_F));
        return SUCCEEDED(hr);
    }

    // 動くタイルを今のコマに差し替える (止まった絵では元のタイルに戻す)。
    void Animate(const WorldDraw2DFrame& f, Batch& b, const game_x_2d::Image2D& img, const space2d::GridCut& cut, const tilemap::TileMotion& motion) {
        animating_ = animating_ || f.animate;
        for (Batch::Moving& m : b.moving) {
            const TileValue want = f.animate ? motion.At(m.value, f.animTime) : m.value;
            if (want == m.shown) continue;
            D2D1_RECT_U from{};
            if (!SourceRect(img, cut, want, from)) continue;
            b.batch->SetSprites(m.sprite, 1, nullptr, &from);
            m.shown = want;
        }
    }

    bool animating_ = false;
    uint64_t generation_ = 0;
    ID2D1DeviceContext* dc_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext3> dc3_;
    std::unordered_map<int, LayerCache> layers_;  // 層のエンティティごと
    std::unordered_map<std::string, TilesetCache> tilesets_;
};

}  // namespace

std::unique_ptr<game_x_2d::WorldDrawer2D> CreateTileDraw() { return std::make_unique<TileDraw>(); }

}  // namespace rm::game_x_tilemap
