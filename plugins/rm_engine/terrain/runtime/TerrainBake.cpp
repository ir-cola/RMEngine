#include "rm_engine/terrain/runtime/TerrainBake.h"

#include "base/ByteChunks.h"
#include "core/paint/Runs.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Splat.h"

#include <algorithm>
#include <cstring>
#include <format>

namespace rm::terrain {

namespace {

constexpr char kMagic[8] = {'R', 'M', 'T', 'E', 'R', 'R', 0, 0};
constexpr char kChunkMagic[8] = {'R', 'M', 'T', 'C', 'H', 'N', 'K', 0};
constexpr uint32_t kBakedChunkFormat = 1;

void WriteHead(ByteWriter& o, const TerrainData& data) {
    o.Chunk("TERR", [&] {
        o.Put<float>(data.size.cell);
        o.Put<uint32_t>(static_cast<uint32_t>(data.size.chunksX));
        o.Put<uint32_t>(static_cast<uint32_t>(data.size.chunksZ));
        o.Put<float>(data.size.low);
        o.Put<float>(data.size.high);
        o.Put<uint32_t>(static_cast<uint32_t>(data.layers.size()));
        for (const TerrainLayer& l : data.layers) {
            o.Put<int32_t>(l.id);
            o.Str(l.name);
            o.Str(l.material.guid);
            o.Put<float>(l.tile);
            o.Str(l.area);  // (形式 2 から)
            o.Put<uint32_t>(l.triplanar ? 1u : 0u);  // (形式 3 から)
        }
    });
    if (!data.foliage.empty()) {
        o.Chunk("FOLK", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(data.foliage.size()));
            for (const TerrainFoliage& f : data.foliage) {
                o.Put<int32_t>(f.id);
                o.Str(f.kind.guid);
            }
        });
    }
}

}  // namespace

bool StreamWhenBaked(const TerrainSize& size) { return size.chunksX * size.chunksZ > kStreamChunks; }

std::string WriteBakedTerrainHeader(const TerrainData& data) {
    ByteWriter o;
    o.bytes.assign(kMagic, kMagic + 8);
    o.Put<uint32_t>(kBakedTerrainFormat);
    WriteHead(o, data);
    const TerrainOverview overview = MakeOverview(data);
    o.Chunk("OVRV", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(overview.width));
        o.Put<uint32_t>(static_cast<uint32_t>(overview.depth));
        for (const uint16_t h : overview.heights) o.Put<uint16_t>(h);
    });
    o.Chunk("PART", [&] { o.Put<uint32_t>(1); });
    return o.bytes;
}

std::string WriteBakedChunk(const TerrainData& data, const TerrainChunk& chunk) {
    ByteWriter o;
    o.bytes.assign(kChunkMagic, kChunkMagic + 8);
    o.Put<uint32_t>(kBakedChunkFormat);
    o.bytes += PackChunk(chunk, data.size);
    return o.bytes;
}

std::shared_ptr<TerrainChunk> ReadBakedChunk(std::string_view bytes, const TerrainSize& size, int cx, int cz) {
    if (bytes.size() < 12 || std::memcmp(bytes.data(), kChunkMagic, 8) != 0) return nullptr;
    uint32_t format = 0;
    std::memcpy(&format, bytes.data() + 8, 4);
    if (format == 0 || format > kBakedChunkFormat) return nullptr;
    return UnpackChunk(bytes.substr(12), size, cx, cz);
}

std::string WriteBakedTerrain(const TerrainData& data) {
    ByteWriter o;
    o.bytes.assign(kMagic, kMagic + 8);
    o.Put<uint32_t>(kBakedTerrainFormat);
    WriteHead(o, data);
    o.Chunk("HGHT", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(data.chunks.size()));
        for (const auto& c : data.chunks) {
            o.Put<uint32_t>(static_cast<uint32_t>(c->x));
            o.Put<uint32_t>(static_cast<uint32_t>(c->z));
            o.Put<uint32_t>(static_cast<uint32_t>(c->width));
            o.Put<uint32_t>(static_cast<uint32_t>(c->depth));
            for (const float h : c->heights) o.Put<uint16_t>(Quantize(h, data.size.low, data.size.high));
        }
    });
    uint32_t holed = 0;
    for (const auto& c : data.chunks) holed += c->holes.empty() ? 0u : 1u;
    if (holed > 0) {
        o.Chunk("HOLE", [&] {
            o.Put<uint32_t>(holed);
            for (const auto& c : data.chunks) {
                if (c->holes.empty()) continue;
                o.Put<uint32_t>(static_cast<uint32_t>(c->x));
                o.Put<uint32_t>(static_cast<uint32_t>(c->z));
                o.Str(EncodeChunk(data, *c).holes);  // (.rmterrain と同じランレングスの文字: 穴は少ないので小さい)
            }
        });
    }
    uint32_t painted = 0;
    for (const auto& c : data.chunks) painted += c->layers.empty() ? 0u : 1u;
    if (painted > 0) {
        o.Chunk("SPLT", [&] {
            o.Put<uint32_t>(painted);
            for (const auto& c : data.chunks) {
                if (c->layers.empty()) continue;
                o.Put<uint32_t>(static_cast<uint32_t>(c->x));
                o.Put<uint32_t>(static_cast<uint32_t>(c->z));
                o.Put<uint32_t>(static_cast<uint32_t>(c->layers.size()));
                for (const int id : c->layers) o.Put<int32_t>(id);
                o.Str(std::string_view(reinterpret_cast<const char*>(c->weights.data()), c->weights.size()));
            }
        });
    }
    uint32_t dense = 0, planted = 0;
    for (const auto& c : data.chunks) {
        dense += c->foliage.empty() ? 0u : 1u;
        planted += c->plants.empty() ? 0u : 1u;
    }
    if (dense > 0) {
        o.Chunk("DENS", [&] {
            o.Put<uint32_t>(dense);
            for (const auto& c : data.chunks) {
                if (c->foliage.empty()) continue;
                o.Put<uint32_t>(static_cast<uint32_t>(c->x));
                o.Put<uint32_t>(static_cast<uint32_t>(c->z));
                o.Put<uint32_t>(static_cast<uint32_t>(c->foliage.size()));
                for (const int id : c->foliage) o.Put<int32_t>(id);
                o.Str(std::string_view(reinterpret_cast<const char*>(c->density.data()), c->density.size()));
            }
        });
    }
    if (planted > 0) {
        o.Chunk("PLNT", [&] {
            o.Put<uint32_t>(planted);
            for (const auto& c : data.chunks) {
                if (c->plants.empty()) continue;
                o.Put<uint32_t>(static_cast<uint32_t>(c->x));
                o.Put<uint32_t>(static_cast<uint32_t>(c->z));
                o.Put<uint32_t>(static_cast<uint32_t>(c->plants.size()));
                for (const Plant& p : c->plants) {
                    o.Put<int32_t>(p.id);
                    o.Put<float>(p.x);
                    o.Put<float>(p.z);
                    o.Put<float>(p.yaw);
                    o.Put<float>(p.scale);
                }
            }
        });
    }
    return o.bytes;
}

bool IsBakedTerrain(std::string_view bytes) { return bytes.size() >= 12 && std::memcmp(bytes.data(), kMagic, 8) == 0; }

std::optional<TerrainData> ReadBakedTerrain(std::string_view bytes, std::string* error, bool* parts) {
    if (parts) *parts = false;
    auto fail = [&](std::string why) -> std::optional<TerrainData> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    if (!IsBakedTerrain(bytes)) return fail("焼いた地形ではありません");
    uint32_t format = 0;
    std::memcpy(&format, bytes.data() + 8, 4);
    if (format == 0 || format > kBakedTerrainFormat) return fail(std::format("新しい版で焼いた地形です (形式 {} / この版は {} まで)", format, kBakedTerrainFormat));
    TerrainData t;
    bool head = false, heights = false, split = false;
    TerrainOverview overview;
    std::string_view rest = bytes.substr(12);
    for (;;) {
        std::string_view tag, body;
        const ChunkStep step = NextChunk(rest, tag, body);
        if (step == ChunkStep::End) break;
        if (step == ChunkStep::Broken) return fail("焼いた地形が壊れています (途中で切れています)");
        ByteReader c(body);
        if (tag == "TERR") {
            // (2 つ目の TERR は大きさを変えてしまい、前の HGHT の区画が古い幅のまま残る: 断る。2026-12-04)
            if (head) return fail("焼いた地形の TERR が 2 つあります");
            uint32_t cx = 0, cz = 0, layers = 0;
            bool ok = c.Get(t.size.cell) && c.Get(cx) && c.Get(cz) && c.Get(t.size.low) && c.Get(t.size.high) && c.Count(layers, 16);
            t.size.chunksX = static_cast<int>(std::min<uint32_t>(cx, 1u << 16));
            t.size.chunksZ = static_cast<int>(std::min<uint32_t>(cz, 1u << 16));
            for (uint32_t i = 0; ok && i < layers; ++i) {
                TerrainLayer l;
                int32_t id = 0;
                uint32_t triplanar = 0;
                ok = c.Get(id) && c.Str(l.name) && c.Str(l.material.guid) && c.Get(l.tile) && (format < 2 || c.Str(l.area)) && (format < 3 || c.Get(triplanar));
                l.id = id;
                l.triplanar = triplanar != 0;
                t.layers.push_back(std::move(l));
            }
            if (!ok) return fail("焼いた地形の TERR が壊れています");
            if (auto problem = SizeProblem(t.size)) return fail(std::move(*problem));
            t.chunks.resize(static_cast<size_t>(t.size.chunksX * t.size.chunksZ));
            head = true;
        } else if (tag == "HGHT") {
            if (!head) return fail("焼いた地形の HGHT が TERR より前にあります");
            uint32_t n = 0;
            if (!c.Count(n, 16)) return fail("焼いた地形の HGHT が壊れています");
            for (uint32_t k = 0; k < n; ++k) {
                uint32_t x = 0, z = 0, w = 0, d = 0;
                if (!(c.Get(x) && c.Get(z) && c.Get(w) && c.Get(d))) return fail("焼いた地形の HGHT が壊れています");
                if (x >= static_cast<uint32_t>(t.size.chunksX) || z >= static_cast<uint32_t>(t.size.chunksZ)) return fail("焼いた地形の区画が地形の外にあります");
                const int ix = static_cast<int>(x), iz = static_cast<int>(z);
                if (static_cast<int>(w) != OwnedPoints(ix, t.size.chunksX) || static_cast<int>(d) != OwnedPoints(iz, t.size.chunksZ)) {
                    return fail(std::format("焼いた地形の区画 ({}, {}) の点の数が合いません", x, z));
                }
                auto& slot = t.chunks[static_cast<size_t>(iz * t.size.chunksX + ix)];
                if (slot) return fail(std::format("焼いた地形の区画 ({}, {}) が 2 つあります", x, z));
                auto chunk = std::make_shared<TerrainChunk>();
                chunk->x = ix;
                chunk->z = iz;
                chunk->width = static_cast<int>(w);
                chunk->depth = static_cast<int>(d);
                chunk->heights.resize(static_cast<size_t>(w) * d);
                if (c.Rest().size() < chunk->heights.size() * 2) return fail("焼いた地形の HGHT が壊れています");
                for (float& h : chunk->heights) {
                    uint16_t v = 0;
                    c.Get(v);
                    h = Dequantize(v, t.size.low, t.size.high);
                }
                chunk->version = NextChunkVersion();
                slot = std::move(chunk);
            }
            heights = true;
        } else if (tag == "HOLE") {
            if (!heights) return fail("焼いた地形の HOLE が HGHT より前にあります");
            uint32_t n = 0;
            if (!c.Count(n, 12)) return fail("焼いた地形の HOLE が壊れています");
            for (uint32_t k = 0; k < n; ++k) {
                uint32_t x = 0, z = 0;
                std::string runs;
                if (!(c.Get(x) && c.Get(z) && c.Str(runs))) return fail("焼いた地形の HOLE が壊れています");
                if (x >= static_cast<uint32_t>(t.size.chunksX) || z >= static_cast<uint32_t>(t.size.chunksZ)) return fail("焼いた地形の穴の区画が地形の外にあります");
                auto& slot = t.chunks[static_cast<size_t>(z * static_cast<uint32_t>(t.size.chunksX) + x)];
                if (!slot) return fail("焼いた地形の穴の区画に高さがありません");
                auto chunk = std::make_shared<TerrainChunk>(*slot);
                const std::vector<int> values = paint::DecodeRuns(runs, chunk->heights.size());
                chunk->holes.assign(chunk->heights.size(), 0);
                bool any = false;
                for (size_t i = 0; i < values.size(); ++i) {
                    chunk->holes[i] = values[i] != 0 ? 1 : 0;
                    any = any || values[i] != 0;
                }
                if (!any) chunk->holes.clear();
                chunk->version = NextChunkVersion();
                slot = std::move(chunk);
            }
        } else if (tag == "SPLT") {  // 塗った層 (段階 4)
            if (!heights) return fail("焼いた地形の SPLT が HGHT より前にあります");
            uint32_t n = 0;
            if (!c.Count(n, 16)) return fail("焼いた地形の SPLT が壊れています");
            for (uint32_t k = 0; k < n; ++k) {
                uint32_t x = 0, z = 0, count = 0;
                if (!(c.Get(x) && c.Get(z) && c.Get(count)) || count == 0 || count > static_cast<uint32_t>(kMaxLayers)) return fail("焼いた地形の SPLT が壊れています");
                if (x >= static_cast<uint32_t>(t.size.chunksX) || z >= static_cast<uint32_t>(t.size.chunksZ)) return fail("焼いた地形の塗った区画が地形の外にあります");
                auto& slot = t.chunks[static_cast<size_t>(z * static_cast<uint32_t>(t.size.chunksX) + x)];
                if (!slot) return fail("焼いた地形の塗った区画に高さがありません");
                auto chunk = std::make_shared<TerrainChunk>(*slot);
                chunk->layers.clear();
                for (uint32_t i = 0; i < count; ++i) {
                    int32_t id = 0;
                    if (!c.Get(id)) return fail("焼いた地形の SPLT が壊れています");
                    chunk->layers.push_back(id);
                }
                std::string weights;
                if (!c.Str(weights) || weights.size() != chunk->heights.size() * count) return fail(std::format("焼いた地形の区画 ({}, {}) の重みの数が合いません", x, z));
                chunk->weights.assign(weights.begin(), weights.end());
                TidyWeights(*chunk, t.FirstLayerId());
                chunk->version = NextChunkVersion();
                slot = std::move(chunk);
            }
        } else if (tag == "OVRV") {  // 粗い高さ (段階 10)
            uint32_t w = 0, d = 0;
            if (!(c.Get(w) && c.Get(d)) || w > 4096 || d > 4096 || c.Rest().size() != static_cast<size_t>(w) * d * 2) return fail("焼いた地形の OVRV が壊れています");
            overview.width = static_cast<int>(w);
            overview.depth = static_cast<int>(d);
            overview.heights.resize(static_cast<size_t>(w) * d);
            for (uint16_t& h : overview.heights) c.Get(h);
        } else if (tag == "PART") {  // 区画は別 (段階 10)
            split = true;
        } else if (tag == "FOLK") {  // 草木の種類 (段階 6)
            uint32_t n = 0;
            if (!c.Count(n, 8) || n > static_cast<uint32_t>(kMaxFoliage)) return fail("焼いた地形の FOLK が壊れています");
            for (uint32_t k = 0; k < n; ++k) {
                TerrainFoliage f;
                int32_t id = 0;
                if (!(c.Get(id) && c.Str(f.kind.guid))) return fail("焼いた地形の FOLK が壊れています");
                f.id = id;
                t.foliage.push_back(std::move(f));
            }
        } else if (tag == "DENS" || tag == "PLNT") {  // 草木の濃さ・1 本ずつの草木 (段階 6)
            if (!heights) return fail(std::format("焼いた地形の {} が HGHT より前にあります", tag));
            uint32_t n = 0;
            if (!c.Count(n, 12)) return fail(std::format("焼いた地形の {} が壊れています", tag));
            for (uint32_t k = 0; k < n; ++k) {
                uint32_t x = 0, z = 0, count = 0;
                if (!(c.Get(x) && c.Get(z) && c.Get(count))) return fail(std::format("焼いた地形の {} が壊れています", tag));
                if (x >= static_cast<uint32_t>(t.size.chunksX) || z >= static_cast<uint32_t>(t.size.chunksZ)) return fail("焼いた地形の草木の区画が地形の外にあります");
                auto& slot = t.chunks[static_cast<size_t>(z * static_cast<uint32_t>(t.size.chunksX) + x)];
                if (!slot) return fail("焼いた地形の草木の区画に高さがありません");
                auto chunk = std::make_shared<TerrainChunk>(*slot);
                if (tag == "DENS") {
                    if (count == 0 || count > static_cast<uint32_t>(kMaxFoliage)) return fail("焼いた地形の DENS が壊れています");
                    chunk->foliage.clear();
                    for (uint32_t i = 0; i < count; ++i) {
                        int32_t id = 0;
                        if (!c.Get(id)) return fail("焼いた地形の DENS が壊れています");
                        chunk->foliage.push_back(id);
                    }
                    std::string density;
                    if (!c.Str(density) || density.size() != chunk->heights.size() * count) return fail(std::format("焼いた地形の区画 ({}, {}) の草木の濃さの数が合いません", x, z));
                    chunk->density.assign(density.begin(), density.end());
                    TidyFoliage(*chunk);
                } else {
                    if (static_cast<uint64_t>(count) * 20 > c.Rest().size()) return fail("焼いた地形の PLNT が壊れています");
                    chunk->plants.clear();
                    for (uint32_t i = 0; i < count; ++i) {
                        Plant p;
                        int32_t id = 0;
                        if (!(c.Get(id) && c.Get(p.x) && c.Get(p.z) && c.Get(p.yaw) && c.Get(p.scale))) return fail("焼いた地形の PLNT が壊れています");
                        p.id = id;
                        chunk->plants.push_back(p);
                    }
                }
                chunk->version = NextChunkVersion();
                slot = std::move(chunk);
            }
        }  // (知らないタグ: 飛ばす)
    }
    if (head && split && !heights) {
        // 区画は別に焼いてある: 粗い高さで代わりの区画を作っておく (読んだら差し替える)。
        if (overview.width != t.size.chunksX * (kChunkCells / kOverviewStep) + 1 || overview.depth != t.size.chunksZ * (kChunkCells / kOverviewStep) + 1) {
            return fail("焼いた地形の OVRV の大きさが合いません");
        }
        for (int cz = 0; cz < t.size.chunksZ; ++cz) {
            for (int cx = 0; cx < t.size.chunksX; ++cx) t.chunks[static_cast<size_t>(cz * t.size.chunksX + cx)] = PlaceholderChunk(t.size, overview, cx, cz);
        }
        if (parts) *parts = true;
        return t;
    }
    if (!head || !heights) return fail("焼いた地形に TERR か HGHT がありません");
    for (const auto& c : t.chunks) {
        if (!c) return fail("焼いた地形の区画が足りません");
    }
    return t;
}

}  // namespace rm::terrain
