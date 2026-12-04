#include "rm_engine/terrain/runtime/Brush.h"

#include "rm_engine/terrain/runtime/Splat.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace rm::terrain {

float BrushWeight(const BrushSettings& b, float distance) {
    const float r = b.radius;
    if (!(r > 0) || !std::isfinite(distance) || !(distance < r)) return 0.f;
    const float soft = std::isfinite(b.soft) ? std::clamp(b.soft, 0.f, 100.f) / 100.f : 0.f;
    const float inner = r * (1.f - soft);
    if (distance <= inner) return 1.f;
    const float t = (distance - inner) / (r - inner);
    return 1.f - t * t * (3.f - 2.f * t);
}

std::vector<Vec2> StrokePath::Begin(Vec2 at) {
    started_ = true;
    cursor_ = at;
    traveled_ = 0;
    waited_ = 0;
    return {at};
}

std::vector<Vec2> StrokePath::Move(Vec2 at, float dt, float spacing) {
    if (!started_) return Begin(at);
    constexpr size_t kMaxStamps = 4096;  // (1 回にこれより多くは押さない: 遠くへ飛んだときの止まり)
    std::vector<Vec2> out;
    if (!std::isfinite(at.x) || !std::isfinite(at.y)) return out;
    spacing = std::max(std::isfinite(spacing) ? spacing : 1.f, 1e-4f);
    const float dx = at.x - cursor_.x, dz = at.y - cursor_.y;
    const float length = std::sqrt(dx * dx + dz * dz);
    // 前の場所から今の場所までの線の上に、前の判子から spacing ごと。
    float along = 0;
    while (length > 0 && traveled_ + (length - along) >= spacing && out.size() < kMaxStamps) {
        along += spacing - traveled_;
        out.push_back({cursor_.x + dx * (along / length), cursor_.y + dz * (along / length)});
        traveled_ = 0;
        waited_ = 0;
    }
    traveled_ += length - along;
    cursor_ = at;
    // 止めている (ゆっくり動かしている) 間: 時間ごとに今の場所へ。
    waited_ += std::isfinite(dt) ? std::clamp(dt, 0.f, 1.f) : 0.f;
    constexpr float kPeriod = 1.f / kStampsPerSecond;
    while (waited_ >= kPeriod && out.size() < kMaxStamps) {
        out.push_back(at);
        waited_ -= kPeriod;
        traveled_ = 0;
    }
    return out;
}

namespace {

// 塗る: 点ごとに、持ち主の区画の写しの重みを変える。中身の変わった区画だけ差し替える。
std::vector<ChunkSwap> PaintStamp(TerrainData& t, const BrushSettings& b, float strength, bool invert, int x0, int x1, int z0, int z1, Vec2 at,
                                  StampCarry* carry) {
    std::vector<ChunkSwap> swaps;
    if (t.LayerIndex(b.layer) < 0) return swaps;  // (無い層は塗らない)
    const float s = t.size.cell;
    const int first = t.FirstLayerId();
    std::map<int, std::shared_ptr<TerrainChunk>> copies;  // 区画の番号 -> 新しい写し (変わったものだけ残す)
    std::map<int, bool> changed;
    for (int pz = z0; pz <= z1; ++pz) {
        for (int px = x0; px <= x1; ++px) {
            const float ddx = static_cast<float>(px) * s - at.x, ddz = static_cast<float>(pz) * s - at.y;
            const float w = BrushWeight(b, std::sqrt(ddx * ddx + ddz * ddz));
            if (w <= 0.f) continue;
            const int index = t.OwnerOf(px, pz);
            auto& copy = copies[index];
            if (!copy) copy = std::make_shared<TerrainChunk>(*t.chunks[static_cast<size_t>(index)]);
            if (invert && b.layer == first && copy->layers.empty()) continue;  // (1 つ目の層だけ: 薄くできない)
            const int k = EnsureChunkLayer(*copy, b.layer, first);
            const int to = invert && b.layer != first ? EnsureChunkLayer(*copy, first, first) : 0;  // (薄くした分を受ける層)
            const size_t n = copy->layers.size();
            const size_t p = static_cast<size_t>((pz - copy->z * kChunkCells) * copy->width + (px - copy->x * kChunkCells));
            float amount = (invert ? -1.f : 1.f) * strength * w;
            if (carry) {  // 重みの 1 目盛り (1 / 255) に届かなかった分を持ち越す
                float& rest = carry->rest[static_cast<int64_t>(pz) * t.PointsX() + px];
                amount = std::clamp(amount + rest, -1.f, 1.f);
                rest = amount - std::round(amount * static_cast<float>(kFullWeight)) / static_cast<float>(kFullWeight);
            }
            if (AddWeight(std::span<uint8_t>(copy->weights.data() + p * n, n), static_cast<size_t>(k), amount, static_cast<size_t>(to))) changed[index] = true;
        }
    }
    for (auto& [index, copy] : copies) {
        if (!changed[index]) continue;
        TidyWeights(*copy, first);
        copy->version = NextChunkVersion();
        auto& slot = t.chunks[static_cast<size_t>(index)];
        swaps.push_back({index, slot});
        slot = std::move(copy);
    }
    return swaps;
}

}  // namespace

std::vector<ChunkSwap> ApplyStamp(TerrainData& t, BrushTool tool, const BrushSettings& b, bool invert, Vec2 at, StampCarry* carry) {
    std::vector<ChunkSwap> swaps;
    if (!std::isfinite(at.x) || !std::isfinite(at.y) || t.chunks.empty()) return swaps;
    BrushSettings brush = b;
    brush.radius = std::clamp(std::isfinite(b.radius) ? b.radius : 1.f, kMinBrushRadius, kMaxBrushRadius);
    const float r = brush.radius, s = t.size.cell;
    const float strength = std::isfinite(b.strength) ? std::clamp(b.strength, 0.f, 1.f) : 0.f;
    const int x0 = std::max(0, static_cast<int>(std::ceil((at.x - r) / s))), x1 = std::min(t.PointsX() - 1, static_cast<int>(std::floor((at.x + r) / s)));
    const int z0 = std::max(0, static_cast<int>(std::ceil((at.y - r) / s))), z1 = std::min(t.PointsZ() - 1, static_cast<int>(std::floor((at.y + r) / s)));
    if (x0 > x1 || z0 > z1) return swaps;
    if (tool == BrushTool::Paint) return PaintStamp(t, brush, strength, invert, x0, x1, z0, z1, at, carry);
    const float low = t.size.low, high = t.size.high;
    const float amount = r * kRaisePerRadius;
    // まず新しい値を全部出す (ならすの平均は判子の前の高さで)、それから書く。
    struct Change {
        int px, pz;
        float height;
        int hole;  // -1: 変えない
    };
    std::vector<Change> changes;
    for (int pz = z0; pz <= z1; ++pz) {
        for (int px = x0; px <= x1; ++px) {
            const float ddx = static_cast<float>(px) * s - at.x, ddz = static_cast<float>(pz) * s - at.y;
            const float w = BrushWeight(brush, std::sqrt(ddx * ddx + ddz * ddz));
            if (w <= 0.f) continue;
            // 持っている高さ (16 ビットに丸めた値) と、なぞりが持ち越している端数を足した「本当の」高さから計算する。
            const float stored = t.Point(px, pz);
            float* rest = carry && tool != BrushTool::Hole ? &carry->rest[static_cast<int64_t>(pz) * t.PointsX() + px] : nullptr;
            const float h = stored + (rest ? *rest : 0.f);
            float next = h;
            int hole = -1;
            switch (tool) {
                case BrushTool::Raise:
                case BrushTool::Lower: {
                    const bool up = (tool == BrushTool::Raise) != invert;
                    next = h + (up ? 1.f : -1.f) * strength * w * amount;
                    break;
                }
                case BrushTool::Smooth: {
                    float sum = 0;
                    int n = 0;
                    for (int j = std::max(pz - 1, 0); j <= std::min(pz + 1, t.PointsZ() - 1); ++j) {
                        for (int i = std::max(px - 1, 0); i <= std::min(px + 1, t.PointsX() - 1); ++i) {
                            sum += t.Point(i, j);
                            ++n;
                        }
                    }
                    next = h + strength * w * (sum / static_cast<float>(n) - h);
                    break;
                }
                case BrushTool::Flatten:
                    next = h + strength * w * ((std::isfinite(b.target) ? b.target : h) - h);
                    break;
                case BrushTool::Hole:
                    if (w > 0.5f) hole = invert ? 0 : 1;
                    break;
                case BrushTool::Paint: break;  // (上の PaintStamp)
            }
            const float wanted = next;
            next = Dequantize(Quantize(next, low, high), low, high);  // (範囲に切り詰め、ファイルと同じ 16 ビットの値に)
            // 丸めて書けなかった分を次の判子へ (範囲の端で切り詰めた分は持ち越さない: 端に貼り付いたあとすぐ戻れる)。
            if (rest) *rest = std::isfinite(wanted) && wanted >= low && wanted <= high ? wanted - next : 0.f;
            const bool heightChanged = next != stored;
            const bool holeChanged = hole >= 0 && (hole != 0) != t.Hole(px, pz);
            if (heightChanged || holeChanged) changes.push_back({px, pz, next, holeChanged ? hole : -1});
        }
    }
    if (changes.empty()) return swaps;
    std::map<int, std::shared_ptr<TerrainChunk>> copies;  // 区画の番号 -> 新しい写し (番号の順に返す)
    for (const Change& c : changes) {
        const int index = t.OwnerOf(c.px, c.pz);
        auto& copy = copies[index];
        if (!copy) copy = std::make_shared<TerrainChunk>(*t.chunks[static_cast<size_t>(index)]);
        const size_t k = static_cast<size_t>((c.pz - copy->z * kChunkCells) * copy->width + (c.px - copy->x * kChunkCells));
        copy->heights[k] = c.height;
        if (c.hole >= 0) {
            if (copy->holes.empty()) copy->holes.assign(copy->heights.size(), 0);
            copy->holes[k] = static_cast<uint8_t>(c.hole);
        }
    }
    for (auto& [index, copy] : copies) {
        if (std::none_of(copy->holes.begin(), copy->holes.end(), [](uint8_t v) { return v != 0; })) copy->holes.clear();
        copy->version = NextChunkVersion();
        auto& slot = t.chunks[static_cast<size_t>(index)];
        swaps.push_back({index, slot});
        slot = std::move(copy);
    }
    return swaps;
}

}  // namespace rm::terrain
