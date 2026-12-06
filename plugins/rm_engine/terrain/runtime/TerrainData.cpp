#include "rm_engine/terrain/runtime/TerrainData.h"

#include "base/Base64.h"
#include "base/ByteChunks.h"
#include "core/paint/Runs.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <numbers>

namespace rm::terrain {

uint64_t NextChunkVersion() {
    static std::atomic<uint64_t> next{0};
    return ++next;
}

int TerrainData::OwnerOf(int px, int pz) const {
    px = std::clamp(px, 0, PointsX() - 1);
    pz = std::clamp(pz, 0, PointsZ() - 1);
    return OwnerChunk(pz, size.chunksZ) * size.chunksX + OwnerChunk(px, size.chunksX);
}

uint64_t ChunkContentHash(const TerrainChunk& c) {
    uint64_t h = 1469598103934665603ull;  // (FNV-1a。並びの前に長さを混ぜる: 境目のずれで同じにならない)
    auto bytes = [&h](const void* p, size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    auto num = [&](int64_t v) { bytes(&v, sizeof v); };
    auto list = [&](const auto& v) {
        num(static_cast<int64_t>(v.size()));
        if (!v.empty()) bytes(v.data(), v.size() * sizeof(v[0]));
    };
    num(c.x), num(c.z), num(c.width), num(c.depth);
    list(c.heights);
    list(c.holes);
    list(c.layers);
    list(c.weights);
    list(c.foliage);
    list(c.density);
    num(static_cast<int64_t>(c.plants.size()));
    for (const Plant& p : c.plants) {
        num(p.id);
        for (const float f : {p.x, p.z, p.yaw, p.scale}) bytes(&f, sizeof f);
    }
    return h;
}

float TerrainData::Point(int px, int pz) const {
    px = std::clamp(px, 0, PointsX() - 1);
    pz = std::clamp(pz, 0, PointsZ() - 1);
    // 持ち主の区画: 端の 1 列は端の区画のもの。
    const int cx = OwnerChunk(px, size.chunksX), cz = OwnerChunk(pz, size.chunksZ);
    const TerrainChunk& c = Chunk(cx, cz);
    return c.heights[static_cast<size_t>((pz - cz * kChunkCells) * c.width + (px - cx * kChunkCells))];
}

int TerrainData::LayerIndex(int id) const {
    for (size_t i = 0; i < layers.size(); ++i) {
        if (layers[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

int TerrainData::FoliageIndex(int id) const {
    for (size_t i = 0; i < foliage.size(); ++i) {
        if (foliage[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

int TerrainData::ChunkAt(float x, float z) const {
    const float s = size.cell;
    auto point = [&](float v, int points) {
        if (!std::isfinite(v)) return 0;
        return static_cast<int>(std::clamp(std::floor(v / s), 0.f, static_cast<float>(points - 1)));
    };
    return OwnerOf(point(x, PointsX()), point(z, PointsZ()));
}

bool TerrainData::Hole(int px, int pz) const {
    if (px < 0 || pz < 0 || px >= PointsX() || pz >= PointsZ()) return false;
    const int cx = OwnerChunk(px, size.chunksX), cz = OwnerChunk(pz, size.chunksZ);
    return Chunk(cx, cz).Hole(px - cx * kChunkCells, pz - cz * kChunkCells);
}

uint16_t Quantize(float height, float low, float high) {
    if (!(high > low) || !std::isfinite(height)) return 0;
    const float t = std::clamp((height - low) / (high - low), 0.f, 1.f);
    return static_cast<uint16_t>(std::lround(t * 65535.f));
}

float Dequantize(uint16_t value, float low, float high) { return low + (high - low) * (static_cast<float>(value) / 65535.f); }

std::optional<std::string> SizeProblem(const TerrainSize& s) {
    if (!(s.cell >= kMinCell - 1e-6f && s.cell <= kMaxCell + 1e-6f)) return std::format("マスの大きさは {} 〜 {} m です ({} m)", kMinCell, kMaxCell, s.cell);
    if (s.chunksX < 1 || s.chunksZ < 1 || s.chunksX > kMaxChunksPerSide || s.chunksZ > kMaxChunksPerSide) {
        return std::format("区画の数は 1 辺 1 〜 {} です ({} x {})", kMaxChunksPerSide, s.chunksX, s.chunksZ);
    }
    if (!std::isfinite(s.low) || !std::isfinite(s.high) || !(s.high > s.low)) return std::format("高さの範囲の上が下より高くありません ({} 〜 {} m)", s.low, s.high);
    return std::nullopt;
}

namespace {

TerrainSize SizeOf(const TerrainFile& f) { return {f.cell, f.chunksX, f.chunksZ, f.low, f.high}; }

// 穴の並びを決まった形に: 1 つも無ければ空。
void Tidy(std::vector<uint8_t>& holes) {
    if (std::none_of(holes.begin(), holes.end(), [](uint8_t v) { return v != 0; })) holes.clear();
}

}  // namespace

std::optional<TerrainData> DecodeTerrainHeader(const TerrainFile& file, std::string* error) {
    TerrainData t;
    t.size = SizeOf(file);
    if (auto problem = SizeProblem(t.size)) {
        if (error) *error = std::move(*problem);
        return std::nullopt;
    }
    t.layers = file.layers;
    t.foliage = file.foliage;
    if (t.foliage.size() > static_cast<size_t>(kMaxFoliage)) {
        if (error) *error = std::format("草木の種類が多すぎます ({} / {} まで)", t.foliage.size(), kMaxFoliage);
        return std::nullopt;
    }
    t.chunks.resize(static_cast<size_t>(t.size.chunksX * t.size.chunksZ));
    return t;
}

std::shared_ptr<TerrainChunk> DecodeChunk(const TerrainData& head, const TerrainChunkFile& cf, std::string* error) {
    auto fail = [&](std::string why) -> std::shared_ptr<TerrainChunk> {
        if (error) *error = std::move(why);
        return nullptr;
    };
    const TerrainData& t = head;
    if (cf.x < 0 || cf.z < 0 || cf.x >= t.size.chunksX || cf.z >= t.size.chunksZ) {
        return fail(std::format("区画 ({}, {}) が地形の外にあります (区画は {} x {})", cf.x, cf.z, t.size.chunksX, t.size.chunksZ));
    }
    {
        const auto bytes = DecodeBase64(cf.heights);
        if (!bytes) return fail(std::format("区画 ({}, {}) の高さが base64 として読めません", cf.x, cf.z));
        auto c = std::make_shared<TerrainChunk>();
        c->x = cf.x;
        c->z = cf.z;
        c->width = OwnedPoints(cf.x, t.size.chunksX);
        c->depth = OwnedPoints(cf.z, t.size.chunksZ);
        const size_t count = static_cast<size_t>(c->width) * static_cast<size_t>(c->depth);
        if (bytes->size() != count * 2) {
            return fail(std::format("区画 ({}, {}) の高さの数が合いません ({} 個のはずが {} バイト)", cf.x, cf.z, count, bytes->size()));
        }
        c->heights.resize(count);
        for (size_t i = 0; i < count; ++i) {
            const uint16_t v = static_cast<uint16_t>((*bytes)[i * 2] | ((*bytes)[i * 2 + 1] << 8));
            c->heights[i] = Dequantize(v, t.size.low, t.size.high);
        }
        if (!cf.holes.empty()) {  // (読めない値は 0 = 地面。数の合わない分は 0 で埋める / 捨てる: Runs.h)
            const std::vector<int> runs = paint::DecodeRuns(cf.holes, count);
            c->holes.resize(count);
            for (size_t i = 0; i < count; ++i) c->holes[i] = runs[i] != 0 ? 1 : 0;
            Tidy(c->holes);
        }
        if (!cf.layers.empty() || !cf.weights.empty()) {  // 塗った層 (段階 4)
            const auto w = DecodeBase64(cf.weights);
            if (!w) return fail(std::format("区画 ({}, {}) の重みが base64 として読めません", cf.x, cf.z));
            if (cf.layers.size() > static_cast<size_t>(kMaxLayers) || w->size() != count * cf.layers.size()) {
                return fail(std::format("区画 ({}, {}) の重みの数が合いません (層 {} つ・{} バイト)", cf.x, cf.z, cf.layers.size(), w->size()));
            }
            for (size_t i = 0; i < cf.layers.size(); ++i) {
                if (std::find(cf.layers.begin(), cf.layers.begin() + static_cast<ptrdiff_t>(i), cf.layers[i]) != cf.layers.begin() + static_cast<ptrdiff_t>(i)) {
                    return fail(std::format("区画 ({}, {}) に同じ層 ({}) が 2 つあります", cf.x, cf.z, cf.layers[i]));
                }
            }
            c->layers = cf.layers;
            c->weights.assign(w->begin(), w->end());
            TidyWeights(*c, t.FirstLayerId());  // (合計を 255 に・使わない層を外す)
        }
        if (!cf.foliage.empty() || !cf.density.empty()) {  // 草木の濃さ (段階 6)
            const auto d = DecodeBase64(cf.density);
            if (!d) return fail(std::format("区画 ({}, {}) の草木の濃さが base64 として読めません", cf.x, cf.z));
            if (cf.foliage.size() > static_cast<size_t>(kMaxFoliage) || d->size() != count * cf.foliage.size()) {
                return fail(std::format("区画 ({}, {}) の草木の濃さの数が合いません (種類 {} つ・{} バイト)", cf.x, cf.z, cf.foliage.size(), d->size()));
            }
            for (size_t i = 0; i < cf.foliage.size(); ++i) {
                if (std::find(cf.foliage.begin(), cf.foliage.begin() + static_cast<ptrdiff_t>(i), cf.foliage[i]) != cf.foliage.begin() + static_cast<ptrdiff_t>(i)) {
                    return fail(std::format("区画 ({}, {}) に同じ草木 ({}) が 2 つあります", cf.x, cf.z, cf.foliage[i]));
                }
            }
            c->foliage = cf.foliage;
            c->density.assign(d->begin(), d->end());
            TidyFoliage(*c);
        }
        for (const TerrainPlantFile& pf : cf.plants) {  // 1 本ずつの草木 (読めない数の物は捨てる)
            if (!std::isfinite(pf.x) || !std::isfinite(pf.z) || !std::isfinite(pf.yaw) || !std::isfinite(pf.scale)) continue;
            c->plants.push_back({pf.id, pf.x, pf.z, pf.yaw, pf.scale});
        }
        c->version = NextChunkVersion();
        return c;
    }
}

std::optional<TerrainData> DecodeTerrain(const TerrainFile& file, std::string* error) {
    auto fail = [&](std::string why) -> std::optional<TerrainData> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    auto head = DecodeTerrainHeader(file, error);
    if (!head) return std::nullopt;
    TerrainData& t = *head;
    if (file.chunks.empty()) return fail("区画が別のファイルにある地形です (区画のファイルを一緒に読みます)");
    for (const TerrainChunkFile& cf : file.chunks) {
        auto c = DecodeChunk(t, cf, error);
        if (!c) return std::nullopt;
        auto& slot = t.chunks[static_cast<size_t>(cf.z * t.size.chunksX + cf.x)];
        if (slot) return fail(std::format("区画 ({}, {}) が 2 つあります", cf.x, cf.z));
        slot = std::move(c);
    }
    for (int cz = 0; cz < t.size.chunksZ; ++cz) {
        for (int cx = 0; cx < t.size.chunksX; ++cx) {
            if (!t.chunks[static_cast<size_t>(cz * t.size.chunksX + cx)]) return fail(std::format("区画 ({}, {}) がありません", cx, cz));
        }
    }
    return t;
}

TerrainChunkFile EncodeChunk(const TerrainData& data, const TerrainChunk& c) {
    std::string raw(c.heights.size() * 2, '\0');
    for (size_t i = 0; i < c.heights.size(); ++i) {
        const uint16_t v = Quantize(c.heights[i], data.size.low, data.size.high);
        raw[i * 2] = static_cast<char>(v & 0xFF);
        raw[i * 2 + 1] = static_cast<char>(v >> 8);
    }
    TerrainChunkFile f;
    f.x = c.x;
    f.z = c.z;
    f.heights = EncodeBase64(raw);
    if (std::any_of(c.holes.begin(), c.holes.end(), [](uint8_t v) { return v != 0; })) {
        const std::vector<int> values(c.holes.begin(), c.holes.end());
        f.holes = paint::EncodeRuns(values);
    }
    if (!c.layers.empty()) {
        f.layers = c.layers;
        f.weights = EncodeBase64(std::string_view(reinterpret_cast<const char*>(c.weights.data()), c.weights.size()));
    }
    if (!c.foliage.empty()) {
        f.foliage = c.foliage;
        f.density = EncodeBase64(std::string_view(reinterpret_cast<const char*>(c.density.data()), c.density.size()));
    }
    f.plants.reserve(c.plants.size());
    for (const Plant& p : c.plants) f.plants.push_back({p.id, p.x, p.z, p.yaw, p.scale});
    return f;
}

TerrainFile EncodeTerrain(const TerrainData& data) {
    TerrainFile f;
    f.cell = data.size.cell;
    f.chunksX = data.size.chunksX;
    f.chunksZ = data.size.chunksZ;
    f.low = data.size.low;
    f.high = data.size.high;
    f.layers = data.layers;
    f.foliage = data.foliage;
    f.chunks.reserve(data.chunks.size());
    for (const auto& c : data.chunks) f.chunks.push_back(EncodeChunk(data, *c));
    return f;
}

std::string PackChunk(const TerrainChunk& c, const TerrainSize& size) {
    ByteWriter o;
    o.Chunk("HGHT", [&] {
        for (const float h : c.heights) o.Put<uint16_t>(Quantize(h, size.low, size.high));
    });
    if (std::any_of(c.holes.begin(), c.holes.end(), [](uint8_t v) { return v != 0; })) {
        o.Chunk("HOLE", [&] { o.bytes.append(reinterpret_cast<const char*>(c.holes.data()), c.holes.size()); });
    }
    if (!c.layers.empty()) {  // (塗った層: 数・番号・重み)
        o.Chunk("SPLT", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(c.layers.size()));
            for (const int id : c.layers) o.Put<int32_t>(id);
            o.bytes.append(reinterpret_cast<const char*>(c.weights.data()), c.weights.size());
        });
    }
    if (!c.foliage.empty()) {  // (草木の濃さ: 数・番号・濃さ)
        o.Chunk("FOLI", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(c.foliage.size()));
            for (const int id : c.foliage) o.Put<int32_t>(id);
            o.bytes.append(reinterpret_cast<const char*>(c.density.data()), c.density.size());
        });
    }
    if (!c.plants.empty()) {  // (1 本ずつの草木)
        o.Chunk("PLNT", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(c.plants.size()));
            for (const Plant& p : c.plants) {
                o.Put<int32_t>(p.id);
                o.Put<float>(p.x);
                o.Put<float>(p.z);
                o.Put<float>(p.yaw);
                o.Put<float>(p.scale);
            }
        });
    }
    return o.bytes;
}

std::shared_ptr<TerrainChunk> UnpackChunk(std::string_view bytes, const TerrainSize& size, int cx, int cz) {
    if (cx < 0 || cz < 0 || cx >= size.chunksX || cz >= size.chunksZ) return nullptr;
    auto c = std::make_shared<TerrainChunk>();
    c->x = cx;
    c->z = cz;
    c->width = OwnedPoints(cx, size.chunksX);
    c->depth = OwnedPoints(cz, size.chunksZ);
    const size_t count = static_cast<size_t>(c->width) * static_cast<size_t>(c->depth);
    // 番号の並びと、点ごとにその数だけのバイト (SPLT・FOLI)。
    auto idsAndBytes = [&](ByteReader& r, std::vector<int>& ids, std::vector<uint8_t>& values, uint32_t limit) {
        uint32_t n = 0;
        if (!r.Get(n) || n == 0 || n > limit) return false;
        for (uint32_t k = 0; k < n; ++k) {
            int32_t id = 0;
            if (!r.Get(id)) return false;
            ids.push_back(id);
        }
        const std::string_view rest = r.Rest();
        if (rest.size() != count * n) return false;
        values.assign(rest.begin(), rest.end());
        return true;
    };
    bool heights = false;
    std::string_view rest = bytes;
    for (;;) {
        std::string_view tag, body;
        const ChunkStep step = NextChunk(rest, tag, body);
        if (step == ChunkStep::End) break;
        if (step == ChunkStep::Broken) return nullptr;
        ByteReader r(body);
        if (tag == "HGHT") {
            if (body.size() != count * 2) return nullptr;
            c->heights.resize(count);
            for (float& h : c->heights) {
                uint16_t v = 0;
                r.Get(v);
                h = Dequantize(v, size.low, size.high);
            }
            heights = true;
        } else if (tag == "HOLE") {
            if (body.size() != count) return nullptr;
            c->holes.resize(count);
            for (size_t i = 0; i < count; ++i) c->holes[i] = body[i] != 0 ? 1 : 0;
            Tidy(c->holes);
        } else if (tag == "SPLT") {
            if (!idsAndBytes(r, c->layers, c->weights, kMaxLayers)) return nullptr;
        } else if (tag == "FOLI") {
            if (!idsAndBytes(r, c->foliage, c->density, kMaxFoliage)) return nullptr;
        } else if (tag == "PLNT") {
            uint32_t n = 0;
            if (!r.Count(n, 20)) return nullptr;
            for (uint32_t k = 0; k < n; ++k) {
                Plant p;
                int32_t id = 0;
                if (!(r.Get(id) && r.Get(p.x) && r.Get(p.z) && r.Get(p.yaw) && r.Get(p.scale))) return nullptr;
                p.id = id;
                c->plants.push_back(p);
            }
        }  // (知らないタグ: 飛ばす)
    }
    if (!heights) return nullptr;
    c->version = NextChunkVersion();
    return c;
}

std::optional<TerrainData> GrowTerrain(const TerrainData& t, int west, int east, int south, int north) {
    if (west < 0 || east < 0 || south < 0 || north < 0) return std::nullopt;
    TerrainSize size = t.size;
    size.chunksX += west + east;
    size.chunksZ += south + north;
    if (SizeProblem(size)) return std::nullopt;
    TerrainData out;
    out.size = size;
    out.layers = t.layers;
    out.foliage = t.foliage;
    const int ox = west * kChunkCells, oz = south * kChunkCells;  // 前の点 (0, 0) は新しい点 (ox, oz)
    for (int cz = 0; cz < size.chunksZ; ++cz) {
        for (int cx = 0; cx < size.chunksX; ++cx) {
            auto c = std::make_shared<TerrainChunk>();
            c->x = cx;
            c->z = cz;
            c->width = OwnedPoints(cx, size.chunksX);
            c->depth = OwnedPoints(cz, size.chunksZ);
            c->heights.resize(static_cast<size_t>(c->width * c->depth));
            c->holes.assign(c->heights.size(), 0);
            // 重み: 前の点の重み (外: 一番近い前の端の点) を層の場所ごとに持ち、使わない層は後で外す。
            const size_t n = std::max<size_t>(t.layers.size(), 1);
            for (size_t k = 0; k < n; ++k) c->layers.push_back(t.layers.empty() ? 0 : t.layers[k].id);
            c->weights.assign(c->heights.size() * n, 0);
            // 草木の濃さ: 前の点の濃さ (外の新しい点: 0。端の点をのばすと、端の草が広がってしまう)。使わない種類は後で外す。
            for (const TerrainFoliage& fo : t.foliage) c->foliage.push_back(fo.id);
            const size_t nf = c->foliage.size();
            c->density.assign(c->heights.size() * nf, 0);
            for (int j = 0; j < c->depth; ++j) {
                for (int i = 0; i < c->width; ++i) {
                    const int px = cx * kChunkCells + i - ox, pz = cz * kChunkCells + j - oz;  // 前の点の番号
                    const size_t k = static_cast<size_t>(j * c->width + i);
                    c->heights[k] = t.Point(px, pz);  // (外: 一番近い前の端の点)
                    c->holes[k] = t.Hole(px, pz) ? 1 : 0;
                    const PointWeights w = WeightsAt(t, px, pz);
                    std::copy_n(w.begin(), n, c->weights.begin() + static_cast<ptrdiff_t>(k * n));
                    if (px >= 0 && pz >= 0 && px < t.PointsX() && pz < t.PointsZ()) {
                        for (size_t f = 0; f < nf; ++f) c->density[k * nf + f] = PointDensity(t, c->foliage[f], px, pz);
                    }
                }
            }
            Tidy(c->holes);
            TidyWeights(*c, out.FirstLayerId());
            TidyFoliage(*c);
            c->version = NextChunkVersion();
            out.chunks.push_back(std::move(c));
        }
    }
    // 1 本ずつの草木: 同じ場所のまま (点の番号がずれた分、地形の角からの m もずれる)。持ち主の区画へ。
    const float dx = static_cast<float>(ox) * size.cell, dz = static_cast<float>(oz) * size.cell;
    for (const auto& old : t.chunks) {
        for (Plant p : old->plants) {
            p.x += dx;
            p.z += dz;
            auto& slot = out.chunks[static_cast<size_t>(out.ChunkAt(p.x, p.z))];
            std::const_pointer_cast<TerrainChunk>(slot)->plants.push_back(p);
        }
    }
    return out;
}

std::optional<TerrainData> ChangeHeightRange(const TerrainData& t, float low, float high) {
    TerrainSize size = t.size;
    size.low = low;
    size.high = high;
    if (SizeProblem(size)) return std::nullopt;
    TerrainData out;
    out.size = size;
    out.layers = t.layers;
    out.foliage = t.foliage;
    for (const auto& old : t.chunks) {
        auto c = std::make_shared<TerrainChunk>(*old);
        for (float& h : c->heights) h = Dequantize(Quantize(h, low, high), low, high);
        c->version = NextChunkVersion();
        out.chunks.push_back(std::move(c));
    }
    return out;
}

std::optional<TerrainData> ReadTerrain(std::string_view bytes, std::string* error) {
    if (IsBakedTerrain(bytes)) return ReadBakedTerrain(bytes, error);
    const auto file = ReadTerrainFile(bytes, error);
    if (!file) return std::nullopt;
    return DecodeTerrain(*file, error);
}

float SampleHeight(float u, float v, float width) {
    constexpr float kTwoPi = 2.f * std::numbers::pi_v<float>;
    auto bump = [&](float cu, float cv, float spread) { return std::exp(-((u - cu) * (u - cu) + (v - cv) * (v - cv)) / spread); };
    const float h = 3.f * std::sin(u * kTwoPi * 4.f) * std::sin(v * kTwoPi * 3.f)  // なだらかな波 (± 3 m)
                    + 45.f * bump(0.75f, 0.72f, 0.012f)                              // 北東の大きな丘
                    + 25.f * bump(0.22f, 0.80f, 0.008f)                              // 北西の小さな丘
                    - 10.f * bump(0.30f, 0.30f, 0.010f);                             // 南西の谷
    // 真ん中 (0.5, 0.5) はほぼ 0 m (置いた所に物を置ける)。小さな地形は低く (512 m で 1 倍)。
    return h * std::min(1.f, width / 512.f);
}

TerrainData NewTerrain(const TerrainSize& size, const std::string& layerName) {
    TerrainData t;
    t.size = size;
    TerrainLayer layer;
    layer.id = 1;
    layer.name = layerName;
    t.layers.push_back(std::move(layer));
    const float width = t.Width();
    const float pointsX = static_cast<float>(t.PointsX() - 1), pointsZ = static_cast<float>(t.PointsZ() - 1);
    for (int cz = 0; cz < size.chunksZ; ++cz) {
        for (int cx = 0; cx < size.chunksX; ++cx) {
            auto c = std::make_shared<TerrainChunk>();
            c->x = cx;
            c->z = cz;
            c->width = OwnedPoints(cx, size.chunksX);
            c->depth = OwnedPoints(cz, size.chunksZ);
            c->heights.resize(static_cast<size_t>(c->width * c->depth));
            for (int j = 0; j < c->depth; ++j) {
                for (int i = 0; i < c->width; ++i) {
                    const float u = static_cast<float>(cx * kChunkCells + i) / pointsX, v = static_cast<float>(cz * kChunkCells + j) / pointsZ;
                    // (ファイルに書くと 16 ビットになる: 同じ値で持つ)
                    const float h = SampleHeight(u, v, width);
                    c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(h, size.low, size.high), size.low, size.high);
                }
            }
            c->version = NextChunkVersion();
            t.chunks.push_back(std::move(c));
        }
    }
    return t;
}

namespace {

// (x, z) のマスと、その中の場所 (0..1)。地形の外: false。
bool CellOf(const TerrainData& t, float x, float z, int& cx, int& cz, float& fx, float& fz) {
    if (!std::isfinite(x) || !std::isfinite(z)) return false;
    const float gx = x / t.size.cell, gz = z / t.size.cell;
    const float maxX = static_cast<float>(t.PointsX() - 1), maxZ = static_cast<float>(t.PointsZ() - 1);
    if (gx < 0 || gz < 0 || gx > maxX || gz > maxZ) return false;
    cx = std::min(static_cast<int>(gx), t.PointsX() - 2);
    cz = std::min(static_cast<int>(gz), t.PointsZ() - 2);
    fx = gx - static_cast<float>(cx);
    fz = gz - static_cast<float>(cz);
    return true;
}

// マス (cx, cz) の東南 (fx >= fz) / 北西の三角形が穴で消えているか (角の点のどれかが穴)。
bool HoleTriangle(const TerrainData& t, int cx, int cz, bool southEast) {
    if (t.Hole(cx, cz) || t.Hole(cx + 1, cz + 1)) return true;
    return southEast ? t.Hole(cx + 1, cz) : t.Hole(cx, cz + 1);
}

}  // namespace

std::optional<float> HeightAt(const TerrainData& t, float x, float z) {
    int cx = 0, cz = 0;
    float fx = 0, fz = 0;
    if (!CellOf(t, x, z, cx, cz, fx, fz)) return std::nullopt;
    if (HoleTriangle(t, cx, cz, fx >= fz)) return std::nullopt;
    const float h00 = t.Point(cx, cz), h11 = t.Point(cx + 1, cz + 1);
    if (fx >= fz) {  // 東南: (x, z)・(x + 1, z + 1)・(x + 1, z)
        const float h10 = t.Point(cx + 1, cz);
        return h00 + fx * (h10 - h00) + fz * (h11 - h10);
    }
    const float h01 = t.Point(cx, cz + 1);  // 北西: (x, z)・(x, z + 1)・(x + 1, z + 1)
    return h00 + fz * (h01 - h00) + fx * (h11 - h01);
}

std::optional<Vec3> NormalAt(const TerrainData& t, float x, float z) {
    int cx = 0, cz = 0;
    float fx = 0, fz = 0;
    if (!CellOf(t, x, z, cx, cz, fx, fz)) return std::nullopt;
    if (HoleTriangle(t, cx, cz, fx >= fz)) return std::nullopt;
    const float s = t.size.cell;
    const float h00 = t.Point(cx, cz), h11 = t.Point(cx + 1, cz + 1);
    // 面の傾き: 高さが x に dhx、z に dhz ずつ変わる面の上向きの法線は (-dhx, 1, -dhz) の向き。
    float dhx = 0, dhz = 0;
    if (fx >= fz) {
        const float h10 = t.Point(cx + 1, cz);
        dhx = (h10 - h00) / s;
        dhz = (h11 - h10) / s;
    } else {
        const float h01 = t.Point(cx, cz + 1);
        dhz = (h01 - h00) / s;
        dhx = (h11 - h01) / s;
    }
    const float len = std::sqrt(dhx * dhx + 1.f + dhz * dhz);
    return Vec3{-dhx / len, 1.f / len, -dhz / len};
}

namespace {

Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// 光線と三角形 (Möller-Trumbore。裏からも当たる)。光線に沿った距離。
std::optional<float> HitTriangle(Vec3 o, Vec3 d, Vec3 a, Vec3 b, Vec3 c) {
    constexpr float kEdge = 1e-5f;  // (マスの縁ちょうどの光線が、隣どうしのすき間を抜けないように)
    const Vec3 e1 = Sub(b, a), e2 = Sub(c, a);
    const Vec3 p = Cross(d, e2);
    const float det = Dot(e1, p);
    if (std::fabs(det) < 1e-12f) return std::nullopt;
    const float inv = 1.f / det;
    const Vec3 tv = Sub(o, a);
    const float u = Dot(tv, p) * inv;
    if (u < -kEdge || u > 1.f + kEdge) return std::nullopt;
    const Vec3 q = Cross(tv, e1);
    const float v = Dot(d, q) * inv;
    if (v < -kEdge || u + v > 1.f + kEdge) return std::nullopt;
    return Dot(e2, q) * inv;
}

}  // namespace

std::optional<TerrainHit> Raycast(const TerrainData& t, Vec3 origin, Vec3 dir, float maxDistance) {
    const float len = std::sqrt(Dot(dir, dir));
    if (!(len > 1e-12f) || !std::isfinite(len) || !std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z)) return std::nullopt;
    const Vec3 d{dir.x / len, dir.y / len, dir.z / len};
    // 地形の箱 (高さは高さの範囲: どの点もその中) に入る所と出る所。
    float t0 = 0, t1 = maxDistance;
    auto slab = [&](float o, float dd, float lo, float hi) {
        if (std::fabs(dd) < 1e-12f) return o >= lo && o <= hi;
        float a = (lo - o) / dd, b = (hi - o) / dd;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        return t0 <= t1;
    };
    if (!slab(origin.x, d.x, 0.f, t.Width()) || !slab(origin.y, d.y, t.size.low - 1.f, t.size.high + 1.f) || !slab(origin.z, d.z, 0.f, t.Depth())) {
        return std::nullopt;
    }
    const float s = t.size.cell;
    const int cellsX = t.PointsX() - 1, cellsZ = t.PointsZ() - 1;
    const float px = origin.x + d.x * t0, pz = origin.z + d.z * t0;
    int ix = std::clamp(static_cast<int>(std::floor(px / s)), 0, cellsX - 1);
    int iz = std::clamp(static_cast<int>(std::floor(pz / s)), 0, cellsZ - 1);
    const int stepX = d.x > 0 ? 1 : d.x < 0 ? -1 : 0, stepZ = d.z > 0 ? 1 : d.z < 0 ? -1 : 0;
    constexpr float kInf = std::numeric_limits<float>::infinity();
    // 次の縦の線 / 横の線を越える距離と、1 マス進むごとの距離 (Amanatides-Woo のマス目のたどり方)。
    float nextX = stepX == 0 ? kInf : t0 + (static_cast<float>(ix + (stepX > 0 ? 1 : 0)) * s - px) / d.x;
    float nextZ = stepZ == 0 ? kInf : t0 + (static_cast<float>(iz + (stepZ > 0 ? 1 : 0)) * s - pz) / d.z;
    const float stepTX = stepX == 0 ? kInf : s / std::fabs(d.x), stepTZ = stepZ == 0 ? kInf : s / std::fabs(d.z);
    auto vertex = [&](int x, int z) { return Vec3{static_cast<float>(x) * s, t.Point(x, z), static_cast<float>(z) * s}; };
    const int limit = cellsX + cellsZ + 4;
    for (int n = 0; n < limit && ix >= 0 && iz >= 0 && ix < cellsX && iz < cellsZ; ++n) {
        // このマスの 2 つの三角形 (光線はマスを距離の順に通るので、最初に当たったマスの近いほうが答え)。
        std::optional<float> best;
        Vec3 a, b, c;
        for (const bool southEast : {true, false}) {
            if (HoleTriangle(t, ix, iz, southEast)) continue;
            const Vec3 p0 = vertex(ix, iz), p1 = southEast ? vertex(ix + 1, iz + 1) : vertex(ix, iz + 1), p2 = southEast ? vertex(ix + 1, iz) : vertex(ix + 1, iz + 1);
            const auto hit = HitTriangle(origin, d, p0, p1, p2);
            if (hit && *hit >= 0.f && *hit <= maxDistance && (!best || *hit < *best)) {
                best = hit;
                a = p0, b = p1, c = p2;
            }
        }
        if (best) {
            TerrainHit h;
            h.distance = *best;
            h.point = {origin.x + d.x * *best, origin.y + d.y * *best, origin.z + d.z * *best};
            Vec3 nrm = Cross(Sub(b, a), Sub(c, a));
            if (nrm.y < 0) nrm = {-nrm.x, -nrm.y, -nrm.z};
            const float nl = std::sqrt(Dot(nrm, nrm));
            h.normal = nl > 0 ? Vec3{nrm.x / nl, nrm.y / nl, nrm.z / nl} : Vec3{0, 1, 0};
            return h;
        }
        if (nextX < nextZ) {
            if (nextX > t1) break;
            ix += stepX;
            nextX += stepTX;
        } else {
            if (nextZ > t1) break;
            iz += stepZ;
            nextZ += stepTZ;
        }
    }
    return std::nullopt;
}

std::optional<TerrainData> DecodeSplitTerrain(const TerrainFile& head, const std::function<std::optional<std::string>(int x, int z)>& part,
                                              std::string* error) {
    if (!head.chunks.empty()) return DecodeTerrain(head, error);
    auto t = DecodeTerrainHeader(head, error);
    if (!t) return std::nullopt;
    for (int cz = 0; cz < t->size.chunksZ; ++cz) {
        for (int cx = 0; cx < t->size.chunksX; ++cx) {
            const auto bytes = part ? part(cx, cz) : std::nullopt;
            if (!bytes) {
                if (error) *error = std::format("区画のファイル {}{} がありません", ChunkPartName(cx, cz), kChunkPartExtension);
                return std::nullopt;
            }
            std::string why;
            const auto cf = ReadChunkPart(*bytes, &why);
            if (!cf) {
                if (error) *error = std::format("区画のファイル {}{} を読めません: {}", ChunkPartName(cx, cz), kChunkPartExtension, why);
                return std::nullopt;
            }
            if (cf->x != cx || cf->z != cz) {
                if (error) *error = std::format("区画のファイル {}{} の中身が別の区画 ({}, {}) です", ChunkPartName(cx, cz), kChunkPartExtension, cf->x, cf->z);
                return std::nullopt;
            }
            auto c = DecodeChunk(*t, *cf, error);
            if (!c) return std::nullopt;
            t->chunks[static_cast<size_t>(cz * t->size.chunksX + cx)] = std::move(c);
        }
    }
    return t;
}

std::string EncodeStamps(std::span<const uint64_t> stamps) {
    std::string raw(stamps.size() * 8, '\0');
    for (size_t i = 0; i < stamps.size(); ++i) {
        for (int b = 0; b < 8; ++b) raw[i * 8 + static_cast<size_t>(b)] = static_cast<char>((stamps[i] >> (8 * b)) & 0xFF);
    }
    return EncodeBase64(raw);
}

std::vector<uint64_t> DecodeStamps(std::string_view text, size_t count) {
    std::vector<uint64_t> out(count, 0);
    const auto raw = DecodeBase64(text);
    if (!raw || raw->size() != count * 8) return out;
    for (size_t i = 0; i < count; ++i) {
        uint64_t v = 0;
        for (int b = 0; b < 8; ++b) v |= static_cast<uint64_t>(static_cast<uint8_t>((*raw)[i * 8 + static_cast<size_t>(b)])) << (8 * b);
        out[i] = v;
    }
    return out;
}

TerrainOverview MakeOverview(const TerrainData& t) {
    TerrainOverview o;
    o.width = t.size.chunksX * (kChunkCells / kOverviewStep) + 1;
    o.depth = t.size.chunksZ * (kChunkCells / kOverviewStep) + 1;
    o.heights.resize(static_cast<size_t>(o.width) * static_cast<size_t>(o.depth));
    for (int j = 0; j < o.depth; ++j) {
        for (int i = 0; i < o.width; ++i) {
            o.heights[static_cast<size_t>(j * o.width + i)] = Quantize(t.Point(i * kOverviewStep, j * kOverviewStep), t.size.low, t.size.high);
        }
    }
    return o;
}

std::shared_ptr<TerrainChunk> PlaceholderChunk(const TerrainSize& size, const TerrainOverview& o, int cx, int cz) {
    auto c = std::make_shared<TerrainChunk>();
    c->x = cx;
    c->z = cz;
    c->width = OwnedPoints(cx, size.chunksX);
    c->depth = OwnedPoints(cz, size.chunksZ);
    c->heights.resize(static_cast<size_t>(c->width) * static_cast<size_t>(c->depth));
    auto at = [&](int i, int j) {
        i = std::clamp(i, 0, std::max(o.width - 1, 0));
        j = std::clamp(j, 0, std::max(o.depth - 1, 0));
        const size_t k = static_cast<size_t>(j) * static_cast<size_t>(o.width) + static_cast<size_t>(i);
        return k < o.heights.size() ? Dequantize(o.heights[k], size.low, size.high) : size.low;
    };
    for (int j = 0; j < c->depth; ++j) {
        for (int i = 0; i < c->width; ++i) {
            const int px = cx * kChunkCells + i, pz = cz * kChunkCells + j;
            const int oi = px / kOverviewStep, oj = pz / kOverviewStep;
            const float fx = static_cast<float>(px - oi * kOverviewStep) / kOverviewStep, fz = static_cast<float>(pz - oj * kOverviewStep) / kOverviewStep;
            const float south = at(oi, oj) + (at(oi + 1, oj) - at(oi, oj)) * fx;
            const float north = at(oi, oj + 1) + (at(oi + 1, oj + 1) - at(oi, oj + 1)) * fx;
            c->heights[static_cast<size_t>(j * c->width + i)] = south + (north - south) * fz;
        }
    }
    c->version = NextChunkVersion();
    return c;
}

}  // namespace rm::terrain
