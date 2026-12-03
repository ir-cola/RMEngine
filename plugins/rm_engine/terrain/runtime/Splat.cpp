#include "rm_engine/terrain/runtime/Splat.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace rm::terrain {

namespace {

// `w` の `skip` 以外を、合計 `total` になるよう今の割合で配り直す (端数は余りの大きい順。同じなら場所の小さい方)。
// ほかが全部 0: `fallback` に全部。
void Spread(std::span<uint8_t> w, size_t skip, int total, size_t fallback) {
    int sum = 0;
    for (size_t j = 0; j < w.size(); ++j) {
        if (j != skip) sum += w[j];
    }
    if (sum == 0) {
        for (size_t j = 0; j < w.size(); ++j) {
            if (j != skip) w[j] = 0;
        }
        if (fallback < w.size() && fallback != skip) w[fallback] = static_cast<uint8_t>(total);
        return;
    }
    std::array<int, 64> rest{};  // (余り: 層は 8 つまでだが、区画の層の数は数えない)
    int given = 0;
    for (size_t j = 0; j < w.size(); ++j) {
        if (j == skip) continue;
        const int exact = w[j] * total;
        const int part = exact / sum;
        rest[j % rest.size()] = exact % sum;
        w[j] = static_cast<uint8_t>(part);
        given += part;
    }
    for (int left = total - given; left > 0; --left) {
        size_t best = w.size();
        for (size_t j = 0; j < w.size(); ++j) {
            if (j == skip || rest[j % rest.size()] < 0) continue;
            if (best == w.size() || rest[j % rest.size()] > rest[best % rest.size()]) best = j;
        }
        if (best == w.size()) break;
        ++w[best];
        rest[best % rest.size()] = -1;  // (1 つの層に 2 度は配らない: 余りの数は層の数より少ない)
    }
}

}  // namespace

bool AddWeight(std::span<uint8_t> w, size_t k, float amount, size_t fallback) {
    if (k >= w.size() || !std::isfinite(amount)) return false;
    const int delta = static_cast<int>(std::lround(std::clamp(amount, -1.f, 1.f) * static_cast<float>(kFullWeight)));
    const int now = w[k];
    int next = std::clamp(now + delta, 0, kFullWeight);
    if (next < now && w.size() == 1) next = now;  // (ほかに層が無い: 減らせない)
    if (next == now) return false;
    const std::vector<uint8_t> before(w.begin(), w.end());
    w[k] = static_cast<uint8_t>(next);
    if (fallback >= w.size() || fallback == k) fallback = k == 0 ? 1 : 0;
    Spread(w, k, kFullWeight - next, fallback);
    return !std::equal(before.begin(), before.end(), w.begin());
}

void NormalizeWeights(std::span<uint8_t> w) {
    if (w.empty()) return;
    int sum = 0;
    for (const uint8_t v : w) sum += v;
    if (sum == kFullWeight) return;
    // (場所 w.size() は無い: ほかが全部 0 なら 0 番へ)
    Spread(w, w.size(), kFullWeight, 0);
}

int ChunkLayerSlot(const TerrainChunk& c, int id) {
    const auto it = std::find(c.layers.begin(), c.layers.end(), id);
    return it == c.layers.end() ? -1 : static_cast<int>(it - c.layers.begin());
}

int EnsureChunkLayer(TerrainChunk& c, int id, int firstId) {
    const size_t points = c.heights.size();
    if (c.layers.empty()) {
        c.layers = {firstId};
        c.weights.assign(points, static_cast<uint8_t>(kFullWeight));
    }
    if (const int at = ChunkLayerSlot(c, id); at >= 0) return at;
    const size_t n = c.layers.size();
    std::vector<uint8_t> grown(points * (n + 1), 0);
    for (size_t p = 0; p < points; ++p) std::copy_n(c.weights.begin() + static_cast<ptrdiff_t>(p * n), n, grown.begin() + static_cast<ptrdiff_t>(p * (n + 1)));
    c.layers.push_back(id);
    c.weights = std::move(grown);
    return static_cast<int>(n);
}

void TidyWeights(TerrainChunk& c, int firstId) {
    const size_t points = c.heights.size();
    size_t n = c.layers.size();
    if (n == 0 || c.weights.size() != points * n) {
        c.layers.clear();
        c.weights.clear();
        return;
    }
    for (size_t p = 0; p < points; ++p) NormalizeWeights(std::span<uint8_t>(c.weights.data() + p * n, n));
    // どの点でも 0 の層を外す (1 つは残す)。
    std::vector<bool> used(n, false);
    for (size_t p = 0; p < points; ++p) {
        for (size_t k = 0; k < n; ++k) used[k] = used[k] || c.weights[p * n + k] != 0;
    }
    if (std::find(used.begin(), used.end(), false) != used.end()) {
        std::vector<int> layers;
        std::vector<size_t> keep;
        for (size_t k = 0; k < n; ++k) {
            if (used[k]) {
                layers.push_back(c.layers[k]);
                keep.push_back(k);
            }
        }
        std::vector<uint8_t> weights(points * keep.size());
        for (size_t p = 0; p < points; ++p) {
            for (size_t j = 0; j < keep.size(); ++j) weights[p * keep.size() + j] = c.weights[p * n + keep[j]];
        }
        c.layers = std::move(layers);
        c.weights = std::move(weights);
        n = c.layers.size();
    }
    if (n == 1 && c.layers[0] == firstId) {  // (全部 1 つ目の層が 255: 塗っていないのと同じ)
        c.layers.clear();
        c.weights.clear();
    }
}

std::vector<int> ChunkSlots(const TerrainData& t, const TerrainChunk& c) {
    std::vector<int> slots(c.layers.size(), 0);
    for (size_t k = 0; k < c.layers.size(); ++k) slots[k] = std::max(t.LayerIndex(c.layers[k]), 0);
    return slots;
}

PointWeights ChunkPointWeights(const TerrainChunk& c, std::span<const int> slots, size_t k) {
    PointWeights out{};
    const size_t n = c.layers.size();
    if (n == 0 || c.weights.size() < (k + 1) * n) {
        out[0] = static_cast<uint8_t>(kFullWeight);
        return out;
    }
    for (size_t j = 0; j < n; ++j) {
        const int slot = j < slots.size() ? std::clamp(slots[j], 0, kMaxLayers - 1) : 0;
        out[static_cast<size_t>(slot)] = static_cast<uint8_t>(std::min(kFullWeight, out[static_cast<size_t>(slot)] + c.weights[k * n + j]));
    }
    return out;
}

PointWeights WeightsAt(const TerrainData& t, int px, int pz) {
    px = std::clamp(px, 0, t.PointsX() - 1);
    pz = std::clamp(pz, 0, t.PointsZ() - 1);
    const int cx = OwnerChunk(px, t.size.chunksX), cz = OwnerChunk(pz, t.size.chunksZ);
    const TerrainChunk& c = t.Chunk(cx, cz);
    const size_t k = static_cast<size_t>((pz - cz * kChunkCells) * c.width + (px - cx * kChunkCells));
    if (c.layers.empty()) return ChunkPointWeights(c, {}, k);
    std::array<int, kMaxLayers> slots{};
    for (size_t j = 0; j < c.layers.size() && j < slots.size(); ++j) slots[j] = std::max(t.LayerIndex(c.layers[j]), 0);
    return ChunkPointWeights(c, std::span<const int>(slots.data(), std::min(c.layers.size(), slots.size())), k);
}

PointRect ChunkPointRect(const TerrainData& t, int chunk) {
    const int cx = chunk % t.size.chunksX, cz = chunk / t.size.chunksX;
    return {cx * kChunkCells, cz * kChunkCells, OwnedPoints(cx, t.size.chunksX), OwnedPoints(cz, t.size.chunksZ)};
}

void PackChunkWeights(const TerrainData& t, int chunk, std::vector<uint8_t>& first, std::vector<uint8_t>& second) {
    const TerrainChunk& c = *t.chunks[static_cast<size_t>(chunk)];
    const size_t points = static_cast<size_t>(c.width) * static_cast<size_t>(c.depth);
    first.assign(points * 4, 0);
    second.assign(points * 4, 0);
    const std::vector<int> slots = ChunkSlots(t, c);
    for (size_t k = 0; k < points; ++k) {
        const PointWeights w = ChunkPointWeights(c, slots, k);
        std::copy_n(w.begin(), 4, first.begin() + static_cast<ptrdiff_t>(k * 4));
        std::copy_n(w.begin() + 4, 4, second.begin() + static_cast<ptrdiff_t>(k * 4));
    }
}

void PackWeights(const TerrainData& t, std::vector<uint8_t>& first, std::vector<uint8_t>& second) {
    const size_t width = static_cast<size_t>(t.PointsX()), depth = static_cast<size_t>(t.PointsZ());
    first.assign(width * depth * 4, 0);
    second.assign(width * depth * 4, 0);
    std::vector<uint8_t> a, b;
    for (int i = 0; i < static_cast<int>(t.chunks.size()); ++i) {
        const PointRect r = ChunkPointRect(t, i);
        PackChunkWeights(t, i, a, b);
        for (int j = 0; j < r.depth; ++j) {
            const size_t from = static_cast<size_t>(j * r.width) * 4, to = (static_cast<size_t>(r.z + j) * width + static_cast<size_t>(r.x)) * 4;
            std::copy_n(a.begin() + static_cast<ptrdiff_t>(from), r.width * 4, first.begin() + static_cast<ptrdiff_t>(to));
            std::copy_n(b.begin() + static_cast<ptrdiff_t>(from), r.width * 4, second.begin() + static_cast<ptrdiff_t>(to));
        }
    }
}

int DominantLayer(const TerrainData& t, int cellX, int cellZ) {
    std::array<int, kMaxLayers> sum{};
    for (const auto& [dx, dz] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
        const PointWeights w = WeightsAt(t, cellX + dx, cellZ + dz);
        for (size_t k = 0; k < sum.size(); ++k) sum[k] += w[k];
    }
    return static_cast<int>(std::max_element(sum.begin(), sum.end()) - sum.begin());  // (同じなら最初: 場所の小さい方)
}

std::optional<std::array<float, kMaxLayers>> LayerWeightsAt(const TerrainData& t, float x, float z) {
    if (!std::isfinite(x) || !std::isfinite(z) || t.chunks.empty()) return std::nullopt;
    const float gx = x / t.size.cell, gz = z / t.size.cell;
    const float maxX = static_cast<float>(t.PointsX() - 1), maxZ = static_cast<float>(t.PointsZ() - 1);
    if (gx < 0 || gz < 0 || gx > maxX || gz > maxZ) return std::nullopt;
    const int ix = std::min(static_cast<int>(gx), t.PointsX() - 2), iz = std::min(static_cast<int>(gz), t.PointsZ() - 2);
    const float fx = gx - static_cast<float>(ix), fz = gz - static_cast<float>(iz);
    const PointWeights w00 = WeightsAt(t, ix, iz), w10 = WeightsAt(t, ix + 1, iz), w01 = WeightsAt(t, ix, iz + 1), w11 = WeightsAt(t, ix + 1, iz + 1);
    std::array<float, kMaxLayers> out{};
    float sum = 0;
    for (size_t k = 0; k < out.size(); ++k) {
        const float a = static_cast<float>(w00[k]) + (static_cast<float>(w10[k]) - static_cast<float>(w00[k])) * fx;
        const float b = static_cast<float>(w01[k]) + (static_cast<float>(w11[k]) - static_cast<float>(w01[k])) * fx;
        out[k] = a + (b - a) * fz;
        sum += out[k];
    }
    if (!(sum > 0)) return std::nullopt;
    for (float& v : out) v /= sum;
    return out;
}

std::optional<int> AddLayer(TerrainData& t, const std::string& name) {
    if (static_cast<int>(t.layers.size()) >= kMaxLayers) return std::nullopt;
    int id = 0;
    for (const TerrainLayer& l : t.layers) id = std::max(id, l.id);
    TerrainLayer layer;
    layer.id = id + 1;
    layer.name = name;
    t.layers.push_back(std::move(layer));
    return id + 1;
}

bool RemoveLayer(TerrainData& t, int id) {
    const int index = t.LayerIndex(id);
    if (index < 0 || t.layers.size() <= 1) return false;
    t.layers.erase(t.layers.begin() + index);
    const int first = t.FirstLayerId();
    for (auto& slot : t.chunks) {
        // (塗っていない区画はそのまま: 1 つ目の層を消したときは、新しい 1 つ目の層がそのまま受ける)
        const int k = ChunkLayerSlot(*slot, id);
        if (k < 0) continue;
        auto c = std::make_shared<TerrainChunk>(*slot);
        EnsureChunkLayer(*c, first, first);  // (ほかの層が 0 の点が受ける層)
        const size_t n = c->layers.size(), points = c->heights.size();
        const size_t to = static_cast<size_t>(ChunkLayerSlot(*c, first));
        for (size_t p = 0; p < points; ++p) {
            std::span<uint8_t> w(c->weights.data() + p * n, n);
            const int gone = w[static_cast<size_t>(k)];
            w[static_cast<size_t>(k)] = 0;
            if (gone > 0) Spread(w, static_cast<size_t>(k), kFullWeight, to);
        }
        TidyWeights(*c, first);
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    return true;
}

}  // namespace rm::terrain
