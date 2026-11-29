#include "rm_engine/tilemap/runtime/TileAuto.h"

#include <algorithm>
#include <set>
#include <utility>

namespace rm::tilemap {

namespace {

uint32_t Key(TileValue v) { return v & 0x00FFFFFFu; }  // (反転は見ない)

std::pair<int, int> At(Cell c) { return {c.x, c.y}; }
using CellSet = std::set<std::pair<int, int>>;

// `dir` の隣 (六角の使わない向きは自分のマス: 呼ぶ側は飛ばすか、数えない)。
Cell Near(GridShape shape, Cell c, int dir) { return NeighborOf(shape, c, dir).value_or(c); }
// 六角の使わない向きか。
bool Unused(GridShape shape, int dir) { return IsHex(shape) && !NeighborOf(shape, {0, 0}, dir); }

// マス c の角 dir (斜めの向き) を共有するマス: 2 つの辺の隣と斜めの隣。
std::array<Cell, 3> Sharing(GridShape shape, Cell c, int dir) {
    return {Near(shape, c, (dir + 7) % kDirCount), Near(shape, c, dir), Near(shape, c, (dir + 1) % kDirCount)};
}

}  // namespace

Cell AutoOffset(int dir) {
    static constexpr Cell kOffsets[kDirCount] = {{0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1}};
    return kOffsets[((dir % kDirCount) + kDirCount) % kDirCount];
}

AutoTable::AutoTable(const Tileset& set) {
    for (const AutoSet& s : set.autoSets) sets_[s.id].mode = s.mode;
    for (const TileInfo& t : set.tiles) {
        if (t.autoSet == 0) continue;
        const auto it = sets_.find(t.autoSet);
        if (it == sets_.end()) continue;  // (消した組の印)
        const TileValue v = MakeTile(t.source, t.column, t.row);
        if (IsEmpty(v)) continue;
        Candidate c;
        c.value = v;
        c.kind = t.autoKind;
        for (int d = 0; d < kDirCount && static_cast<size_t>(d) < t.peering.size(); ++d) c.bits[static_cast<size_t>(d)] = t.peering[static_cast<size_t>(d)];
        c.weight = std::max(t.weight, 0.f);
        const AutoMode mode = it->second.mode;
        Info info{t.autoSet, t.autoKind, c.bits};
        if (mode == AutoMode::Corners) {
            const int k = c.bits[kDirNE];
            info.kind = (k != 0 && c.bits[kDirSE] == k && c.bits[kDirSW] == k && c.bits[kDirNW] == k) ? k : 0;
            c.kind = info.kind;
        } else if (t.autoKind == 0) {
            continue;  // (中の種類が無い: 使わない)
        }
        info_[Key(v)] = info;
        it->second.tiles.push_back(c);
    }
}

const AutoTable::Info* AutoTable::InfoOf(TileValue v) const {
    if (IsEmpty(v)) return nullptr;
    const auto it = info_.find(Key(v));
    return it == info_.end() ? nullptr : &it->second;
}

std::optional<AutoMode> AutoTable::ModeOf(int setId) const {
    const auto it = sets_.find(setId);
    return it == sets_.end() ? std::nullopt : std::optional<AutoMode>(it->second.mode);
}

TileValue AutoTable::Pick(int setId, int kind, const AutoBits& want, Cell at) const {
    const auto it = sets_.find(setId);
    if (it == sets_.end()) return 0;
    const bool hex = IsHex(shape);
    const AutoMode mode = hex ? AutoMode::Blob : it->second.mode;
    std::vector<std::pair<TileValue, float>> best;
    int bestScore = -1;
    for (const Candidate& c : it->second.tiles) {
        if (mode != AutoMode::Corners && c.kind != kind) continue;
        int score = 0;
        for (int d = 0; d < kDirCount; ++d) {
            const size_t k = static_cast<size_t>(d);
            const bool corner = !hex && IsCornerDir(d);
            if (Unused(shape, d)) continue;
            if (mode == AutoMode::Sides && corner) continue;
            if (mode == AutoMode::Corners && !corner) continue;
            const int weight = mode == AutoMode::Blob && !corner ? 4 : 1;
            if (c.bits[k] == want[k]) {
                score += 2 * weight;
            } else if (mode != AutoMode::Corners && c.bits[k] == 0 && want[k] != kind) {
                score += weight;  // (0 = 「同じでない」: 別の種類にも合う。ぴったりの次)
            }
        }
        if (score > bestScore) {
            bestScore = score;
            best.clear();
        }
        if (score == bestScore) best.push_back({c.value, c.weight});
    }
    return PickRandom(best, at, static_cast<uint32_t>(setId * 251 + kind));
}

TileValue AutoTable::SampleOf(int setId, int kind) const {
    const auto mode = ModeOf(setId);
    if (!mode) return 0;
    AutoBits want{};
    if (*mode != AutoMode::Sides) want = {kind, kind, kind, kind, kind, kind, kind, kind};
    if (*mode == AutoMode::Sides) want = {kind, 0, kind, 0, kind, 0, kind, 0};
    return Pick(setId, kind, want, {0, 0});
}

bool AutoTable::HasTiles(int setId, int kind) const {
    const auto it = sets_.find(setId);
    if (it == sets_.end()) return false;
    return std::any_of(it->second.tiles.begin(), it->second.tiles.end(), [&](const Candidate& c) {
        if (it->second.mode != AutoMode::Corners) return c.kind == kind;
        return c.bits[kDirNE] == kind || c.bits[kDirSE] == kind || c.bits[kDirSW] == kind || c.bits[kDirNW] == kind;
    });
}

namespace {

// `changed` (塗った / 消したマス) を組 `setId` の `kind` (0: 消した) として、そのマスと同じ組のまわりを選び直して書く。
bool Resolve(TileStore& store, const CellSet& changed, int setId, int kind, const AutoTable& table, ChunkSet& touched) {
    auto mode = table.ModeOf(setId);
    if (!mode) return false;
    const GridShape shape = table.shape;
    if (IsHex(shape)) mode = AutoMode::Sides;
    auto isChanged = [&](Cell c) { return changed.contains(At(c)); };
    auto memberAt = [&](Cell c) -> const AutoTable::Info* {
        const AutoTable::Info* i = table.InfoOf(store.Get(c));
        return i && i->set == setId ? i : nullptr;
    };
    // 塗ったマス (消したときは除く) と、そのまわりの同じ組のマス。
    CellSet affected;
    for (const auto& [x, y] : changed) {
        if (kind != 0) affected.insert({x, y});
        for (int d = 0; d < kDirCount; ++d) {
            const Cell n = Near(shape, {x, y}, d);
            if (!isChanged(n) && memberAt(n)) affected.insert(At(n));
        }
    }
    auto kindAt = [&](Cell c) {
        if (isChanged(c)) return kind;
        const AutoTable::Info* i = memberAt(c);
        return i ? i->kind : 0;
    };
    // 全部の答えを先に作ってから書く (書いた順で結果が変わらないように)。
    std::vector<std::pair<Cell, TileValue>> out;
    for (const auto& [x, y] : affected) {
        const Cell c{x, y};
        AutoBits want{};
        int self = 0;
        if (*mode == AutoMode::Corners) {
            const AutoTable::Info* had = isChanged(c) ? nullptr : memberAt(c);
            for (const int d : {kDirNE, kDirSE, kDirSW, kDirNW}) {
                const size_t k = static_cast<size_t>(d);
                want[k] = isChanged(c) ? kind : had ? had->bits[k] : 0;
                if (isChanged(c)) continue;
                for (const Cell s : Sharing(shape, c, d)) {
                    if (isChanged(s)) want[k] = kind;
                }
            }
            if (want[kDirNE] == 0 && want[kDirSE] == 0 && want[kDirSW] == 0 && want[kDirNW] == 0) continue;  // (何も無くなる角: そのまま)
        } else {
            self = kindAt(c);
            if (self == 0) continue;
            for (int d = 0; d < kDirCount; d += IsHex(shape) ? 1 : 2) {
                if (!Unused(shape, d)) want[static_cast<size_t>(d)] = kindAt(Near(shape, c, d));
            }
            if (*mode == AutoMode::Blob) {
                for (int d = 1; d < kDirCount; d += 2) {
                    const bool both = want[static_cast<size_t>((d + 7) % kDirCount)] == self && want[static_cast<size_t>((d + 1) % kDirCount)] == self;
                    want[static_cast<size_t>(d)] = both ? kindAt(Near(shape, c, d)) : 0;
                }
            }
        }
        const TileValue v = table.Pick(setId, self, want, c);
        if (!IsEmpty(v)) out.push_back({c, v});
    }
    bool wrote = false;
    for (const auto& [c, v] : out) {
        if (!store.Set(c, v)) continue;
        const Cell k = ChunkOf(c);
        touched.insert({k.x, k.y});
        wrote = true;
    }
    return wrote;
}

bool Clear(TileStore& store, Cell c, ChunkSet& touched) {
    if (!store.Set(c, 0)) return false;
    const Cell k = ChunkOf(c);
    touched.insert({k.x, k.y});
    return true;
}

}  // namespace

bool PaintAuto(TileStore& store, std::span<const Cell> cells, int setId, int kind, const AutoTable& table, ChunkSet& touched) {
    if (kind == 0) return EraseWithAuto(store, cells, table, touched);
    if (!table.HasTiles(setId, kind)) return false;
    CellSet painted;
    for (const Cell& c : cells) painted.insert(At(c));
    return Resolve(store, painted, setId, kind, table, touched);
}

bool EraseWithAuto(TileStore& store, std::span<const Cell> cells, const AutoTable& table, ChunkSet& touched) {
    std::set<int> sets;
    CellSet erased;
    for (const Cell& c : cells) {
        if (const AutoTable::Info* i = table.InfoOf(store.Get(c))) sets.insert(i->set);
        erased.insert(At(c));
    }
    bool changed = false;
    for (const Cell& c : cells) changed = Clear(store, c, touched) || changed;
    if (!changed) return false;
    for (const int s : sets) Resolve(store, erased, s, 0, table, touched);
    return true;
}

bool RepaintAuto(TileStore& store, const AutoTable& table, ChunkSet& touched) {
    std::vector<std::pair<Cell, TileValue>> out;
    for (const auto& [key, chunk] : store.Chunks()) {
        const Cell k{key.second, key.first};
        for (int i = 0; i < kChunkCells; ++i) {
            const AutoTable::Info* info = table.InfoOf(chunk.cells[static_cast<size_t>(i)]);
            if (!info) continue;
            const Cell c = CellOfIndex(k, i);
            auto mode = table.ModeOf(info->set);
            if (!mode) continue;
            const GridShape shape = table.shape;
            if (IsHex(shape)) mode = AutoMode::Sides;
            AutoBits want{};
            int self = 0;
            auto kindAt = [&](Cell n) {
                const AutoTable::Info* j = table.InfoOf(store.Get(n));
                return j && j->set == info->set ? j->kind : 0;
            };
            if (*mode == AutoMode::Corners) {
                want = info->bits;
            } else {
                self = info->kind;
                for (int d = 0; d < kDirCount; ++d) {
                    if (Unused(shape, d) || (!IsHex(shape) && *mode == AutoMode::Sides && IsCornerDir(d))) continue;
                    want[static_cast<size_t>(d)] = kindAt(Near(shape, c, d));
                }
                if (*mode == AutoMode::Blob) {
                    for (int d = 1; d < kDirCount; d += 2) {
                        if (want[static_cast<size_t>((d + 7) % kDirCount)] != self || want[static_cast<size_t>((d + 1) % kDirCount)] != self) {
                            want[static_cast<size_t>(d)] = 0;
                        }
                    }
                }
            }
            const TileValue v = table.Pick(info->set, self, want, c);
            if (!IsEmpty(v)) out.push_back({c, v});
        }
    }
    bool changed = false;
    for (const auto& [c, v] : out) {
        if (!store.Set(c, v)) continue;
        const Cell k = ChunkOf(c);
        touched.insert({k.x, k.y});
        changed = true;
    }
    return changed;
}

Cell PresetSize(AutoMode mode) { return mode == AutoMode::Blob ? Cell{8, 6} : Cell{4, 4}; }

std::vector<PresetTile> PresetLayout(AutoMode mode, int kind, int other) {
    std::vector<int> masks;
    if (mode == AutoMode::Blob) {
        for (int m = 0; m < 256; ++m) {
            int r = m;
            for (int d = 1; d < kDirCount; d += 2) {  // (斜めは隣り合う 2 辺があるときだけ)
                const bool both = (m & (1 << ((d + 7) % kDirCount))) && (m & (1 << ((d + 1) % kDirCount)));
                if (!both) r &= ~(1 << d);
            }
            if (r == m) masks.push_back(m);
        }
    } else {
        for (int m = 0; m < 16; ++m) masks.push_back(m);
    }
    const Cell size = PresetSize(mode);
    std::vector<PresetTile> out;
    for (size_t i = 0; i < masks.size(); ++i) {
        PresetTile t;
        t.dx = static_cast<int>(i) % size.x;
        t.dy = static_cast<int>(i) / size.x;
        for (int d = 0; d < kDirCount; ++d) {
            int bit = -1;
            if (mode == AutoMode::Blob) bit = d;
            if (mode == AutoMode::Sides && !IsCornerDir(d)) bit = d / 2;
            if (mode == AutoMode::Corners && IsCornerDir(d)) bit = d / 2;  // (右上=1・右下=2・左下=4・左上=8)
            if (bit >= 0) t.bits[static_cast<size_t>(d)] = (masks[i] & (1 << bit)) ? kind : other;
        }
        out.push_back(t);
    }
    return out;
}

}  // namespace rm::tilemap
