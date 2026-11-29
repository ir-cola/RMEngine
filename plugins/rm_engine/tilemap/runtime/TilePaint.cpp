#include "rm_engine/tilemap/runtime/TilePaint.h"

#include "core/paint/GridPaint.h"

#include <algorithm>

namespace rm::tilemap {

TileValue Stamp::At(int i, int j) const {
    if (Empty()) return 0;
    const int x = ((i % width) + width) % width, y = ((j % height) + height) % height;
    return tiles[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
}

Stamp StampOfTiles(int source, int column, int row, int width, int height) {
    Stamp s;
    s.width = std::clamp(width, 1, kMaxTileColumn + 1);
    s.height = std::clamp(height, 1, kMaxTileRow + 1);
    s.tiles.reserve(static_cast<size_t>(s.width) * static_cast<size_t>(s.height));
    for (int j = 0; j < s.height; ++j) {
        for (int i = 0; i < s.width; ++i) s.tiles.push_back(MakeTile(source, column + i, row + j));
    }
    return s;
}

Stamp PickStamp(const TileStore& store, Cell a, Cell b) {
    if (paint::RectCount(a, b) > static_cast<long long>(paint::kMaxPaintCells)) return {};
    const int x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    Stamp s;
    s.width = x1 - x0 + 1;
    s.height = y1 - y0 + 1;
    for (int y = y1; y >= y0; --y) {  // (上の行から)
        for (int x = x0; x <= x1; ++x) s.tiles.push_back(store.Get({x, y}));
    }
    return s;
}

namespace {

// 2 x 2 の整数の行列 (画像の向き: x は右、y は下)。
struct Orient {
    int a, b, c, d;  // x' = a x + b y, y' = c x + d y
    bool operator==(const Orient&) const = default;
};
Orient Mul(const Orient& m, const Orient& n) { return {m.a * n.a + m.b * n.c, m.a * n.b + m.b * n.d, m.c * n.a + m.d * n.c, m.c * n.b + m.d * n.d}; }
constexpr Orient kSwap{0, 1, 1, 0}, kMirrorX{-1, 0, 0, 1}, kMirrorY{1, 0, 0, -1}, kSame{1, 0, 0, 1}, kTurn{0, -1, 1, 0};
// 反転のビットの向き (斜め → 左右 → 上下 の順に当てる: Tiled と同じ)。
Orient OrientOf(TileValue flips) {
    Orient m = kSame;
    if (flips & kFlipDiagonal) m = Mul(kSwap, m);
    if (flips & kFlipX) m = Mul(kMirrorX, m);
    if (flips & kFlipY) m = Mul(kMirrorY, m);
    return m;
}

}  // namespace

TileValue TurnTile(TileValue v, TileTurn turn) {
    if (IsEmpty(v)) return v;
    const Orient op = turn == TileTurn::FlipX ? kMirrorX : turn == TileTurn::FlipY ? kMirrorY : kTurn;
    const Orient want = Mul(op, OrientOf(FlipsOf(v)));
    for (int bits = 0; bits < 8; ++bits) {
        const TileValue f = (bits & 1 ? kFlipX : 0) | (bits & 2 ? kFlipY : 0) | (bits & 4 ? kFlipDiagonal : 0);
        if (OrientOf(f) == want) return (v & ~kFlipMask) | f;
    }
    return v;
}

Stamp FlipStampX(const Stamp& s) {
    Stamp out = s;
    if (s.Empty()) return out;
    for (int j = 0; j < s.height; ++j) {
        for (int i = 0; i < s.width; ++i) out.tiles[static_cast<size_t>(j * s.width + i)] = TurnTile(s.At(s.width - 1 - i, j), TileTurn::FlipX);
    }
    return out;
}

Stamp FlipStampY(const Stamp& s) {
    Stamp out = s;
    if (s.Empty()) return out;
    for (int j = 0; j < s.height; ++j) {
        for (int i = 0; i < s.width; ++i) out.tiles[static_cast<size_t>(j * s.width + i)] = TurnTile(s.At(i, s.height - 1 - j), TileTurn::FlipY);
    }
    return out;
}

Stamp RotateStamp(const Stamp& s) {
    if (s.Empty()) return s;
    Stamp out;
    out.width = s.height;
    out.height = s.width;
    out.tiles.resize(s.tiles.size());
    for (int j = 0; j < s.height; ++j) {  // 上の行は右の列に
        for (int i = 0; i < s.width; ++i) out.tiles[static_cast<size_t>(i * out.width + (s.height - 1 - j))] = TurnTile(s.At(i, j), TileTurn::Clockwise);
    }
    return out;
}

uint64_t CellHash(Cell c, uint32_t seed) {
    uint64_t h = (static_cast<uint64_t>(static_cast<uint32_t>(c.x)) << 32) ^ static_cast<uint32_t>(c.y) ^ (static_cast<uint64_t>(seed) << 17);
    // (splitmix64 の仕上げ: 隣のマスでも全く違う数になる)
    h += 0x9E3779B97F4A7C15ull;
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    return h ^ (h >> 31);
}

TileValue PickRandom(std::span<const std::pair<TileValue, float>> choices, Cell at, uint32_t seed) {
    if (choices.empty()) return 0;
    double total = 0;
    for (const auto& [v, w] : choices) total += std::max(w, 0.f);
    const double r = static_cast<double>(CellHash(at, seed) >> 11) * (1.0 / 9007199254740992.0);  // 0 以上 1 未満
    if (total <= 0) return choices[static_cast<size_t>(r * static_cast<double>(choices.size()))].first;
    double left = r * total;
    for (const auto& [v, w] : choices) {
        left -= std::max(w, 0.f);
        if (left < 0) return v;
    }
    for (auto it = choices.rbegin(); it != choices.rend(); ++it) {
        if (it->second > 0) return it->first;
    }
    return choices.back().first;
}

std::vector<Cell> ChunksOf(const ChunkSet& set) {
    std::vector<Cell> out;
    out.reserve(set.size());
    for (const auto& [x, y] : set) out.push_back({x, y});
    return out;
}

namespace {

bool SetCell(TileStore& store, Cell c, TileValue v, ChunkSet& touched) {
    if (!store.Set(c, v)) return false;
    const Cell k = ChunkOf(c);
    touched.insert({k.x, k.y});
    return true;
}

}  // namespace

bool PlaceStamp(TileStore& store, Cell at, const Stamp& stamp, ChunkSet& touched) {
    if (stamp.Empty()) return false;
    bool changed = false;
    for (int j = 0; j < stamp.height; ++j) {
        for (int i = 0; i < stamp.width; ++i) {
            const TileValue v = stamp.At(i, j);
            if (IsEmpty(v)) continue;  // (スポイトで取った空のマスは、下を残す)
            changed = SetCell(store, {at.x + i, at.y - j}, v, touched) || changed;
        }
    }
    return changed;
}

bool FillRect(TileStore& store, Cell a, Cell b, const Stamp& stamp, bool outline, ChunkSet& touched) {
    if (stamp.Empty()) return false;
    const std::vector<Cell> cells = paint::RectCells(a, b, outline);
    if (cells.empty()) return false;
    const int left = std::min(a.x, b.x), top = std::max(a.y, b.y);
    bool changed = false;
    for (const Cell& c : cells) {
        const TileValue v = stamp.At(c.x - left, top - c.y);
        if (IsEmpty(v)) continue;
        changed = SetCell(store, c, v, touched) || changed;
    }
    return changed;
}

bool EraseAt(TileStore& store, Cell at, int width, int height, ChunkSet& touched) {
    bool changed = false;
    for (int j = 0; j < std::max(height, 1); ++j) {
        for (int i = 0; i < std::max(width, 1); ++i) changed = SetCell(store, {at.x + i, at.y - j}, 0, touched) || changed;
    }
    return changed;
}

bool EraseRect(TileStore& store, Cell a, Cell b, bool outline, ChunkSet& touched) {
    bool changed = false;
    for (const Cell& c : paint::RectCells(a, b, outline)) changed = SetCell(store, c, 0, touched) || changed;
    return changed;
}

}  // namespace rm::tilemap
