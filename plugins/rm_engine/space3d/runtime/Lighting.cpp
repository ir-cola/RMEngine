#include "rm_engine/space3d/runtime/Lighting.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace rm::space3d {

namespace {

constexpr float kDeg = std::numbers::pi_v<float> / 180.f;
constexpr float kSpotFadeStart = 0.75f;  // スポットは、半角の 4 分の 3 の内側では全力
constexpr float kPointFov = 95.f;        // 点光源のキューブの各面 (90 より少し広い: やわらかい縁がつながる)
constexpr float kCascadeMix = 0.75f;     // CascadeSplits: 1 = 等比に広がる段、0 = 等しい段

Vec3 DirectionOr(Vec3 d, Vec3 fallback) {
    const Vec3 n = Normalize(d);
    return Length(n) == 0 ? fallback : n;
}

// 点光源 / スポットのシャドウマップのニア面 (深度の精度が許す限り遠く)。
float LocalNear(float range) { return std::clamp(range * 0.01f, 0.02f, 0.5f); }
float LocalFar(float range) { return std::max(range, LocalNear(range) * 2.f); }
float SpotFov(float spotAngle) { return std::min(std::clamp(spotAngle, 1.f, 179.f) * 1.1f + 4.f, 170.f); }

// `dir` の向きに見るカメラの上向き (視線ではないどの上向きでもよい)。
Vec3 UpFor(Vec3 dir) { return std::fabs(dir.y) > 0.99f ? Vec3{0, 0, 1} : Vec3{0, 1, 0}; }

// `range` まで届く `fov` 度の透視シャドウマップが、LightBlock::shadow (y, z) に入れるもの。
void LocalBias(float fov, float range, float out[4]) {
    const float texelPerDistance = 2.f * std::tan(fov * 0.5f * kDeg) / static_cast<float>(kLocalShadowSize);
    const float n = LocalNear(range), f = LocalFar(range);
    out[1] = texelPerDistance * 1.5f;
    // マップの深度の、距離 d の近くでの 1.5 テクセル分のずれ (ワールドでの texelPerDistance x d): 深度 =
    // f / (f - n) x (1 - n / d)、その d あたりの変化は f n / ((f - n) d^2)。
    out[2] = 1.5f * texelPerDistance * f * n / (f - n);
}

}  // namespace

Mat4 SpotShadowMatrix(Vec3 position, Vec3 direction, float spotAngle, float range) {
    const Vec3 dir = DirectionOr(direction, {0, -1, 0});
    return Perspective(SpotFov(spotAngle), 1.f, LocalNear(range), LocalFar(range)) * LookAt(position, position + dir, UpFor(dir));
}

std::array<Mat4, 6> PointShadowMatrices(Vec3 position, float range) {
    const Vec3 sides[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const Mat4 projection = Perspective(kPointFov, 1.f, LocalNear(range), LocalFar(range));
    std::array<Mat4, 6> out;
    for (size_t i = 0; i < 6; ++i) out[i] = projection * LookAt(position, position + sides[i], UpFor(sides[i]));
    return out;
}

float LightWeight(const Light& light, Vec3 eye) {
    const float brightness = (0.2126f * light.color.r + 0.7152f * light.color.g + 0.0722f * light.color.b) * std::max(light.intensity, 0.f);
    const float outside = std::max(Length(light.position - eye) - std::max(light.range, 0.f), 0.f);
    return brightness / (1.f + outside * outside);
}

LightSetup MakeLights(std::span<const Light> lightsIn, Vec3 defaultDirection, const Ambient& ambient, Vec3 eye) {
    LightSetup s;
    const Light fallback{.direction = defaultDirection};
    const std::span<const Light> given = lightsIn.empty() ? std::span<const Light>(&fallback, 1) : lightsIn;
    // まず平行光源、次に目にとって一番大事な点光源 / スポット。
    std::vector<size_t> order(given.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::vector<float> weight(given.size());
    for (size_t i = 0; i < given.size(); ++i) weight[i] = given[i].type == LightType::Directional ? 0.f : LightWeight(given[i], eye);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const bool da = given[a].type == LightType::Directional, db = given[b].type == LightType::Directional;
        if (da != db) return da;
        return !da && weight[a] > weight[b];
    });
    std::vector<Light> sorted;
    sorted.reserve(order.size());
    for (const size_t i : order) sorted.push_back(given[i]);
    const std::span<const Light> used = sorted;
    const size_t n = std::min(used.size(), kMaxLights);
    s.dropped = used.size() - n;
    s.block.info[0] = static_cast<float>(n);
    const float a = std::max(ambient.intensity, 0.f);
    const Color sky = ambient.sky, ground = ambient.ground;
    s.block.ambientSky[0] = sky.r * a, s.block.ambientSky[1] = sky.g * a, s.block.ambientSky[2] = sky.b * a;
    s.block.ambientGround[0] = ground.r * a, s.block.ambientGround[1] = ground.g * a, s.block.ambientGround[2] = ground.b * a;
    for (size_t i = 0; i < n; ++i) {
        const Light& l = used[i];
        const Vec3 dir = DirectionOr(l.direction, {0, -1, 0});
        const float k = std::max(l.intensity, 0.f);
        const float half = std::clamp(l.spotAngle, 1.f, 179.f) * 0.5f;
        s.block.position[i][0] = l.position.x;
        s.block.position[i][1] = l.position.y;
        s.block.position[i][2] = l.position.z;
        s.block.position[i][3] = static_cast<float>(static_cast<int>(l.type));
        s.block.direction[i][0] = dir.x;
        s.block.direction[i][1] = dir.y;
        s.block.direction[i][2] = dir.z;
        s.block.direction[i][3] = std::max(l.range, 0.001f);
        s.block.color[i][0] = l.color.r * k;
        s.block.color[i][1] = l.color.g * k;
        s.block.color[i][2] = l.color.b * k;
        s.block.spot[i][0] = std::cos(half * kDeg);
        s.block.spot[i][1] = std::cos(half * kSpotFadeStart * kDeg);
        s.block.shadow[i][0] = -1.f;
        if (!l.castShadow) continue;
        if (l.type == LightType::Directional) {
            if (s.shadowLight < 0) {
                s.shadowLight = static_cast<int>(i);
                s.shadowDirection = dir;
                s.block.color[i][3] = 1.f;
            }
            continue;
        }
        // 点光源 / スポット: そのマップを、空きがある間だけ。
        const size_t need = l.type == LightType::Point ? 6 : 1;
        if (s.localSlices + need > kLocalShadowSlices) {
            ++s.shadowsLeftOut;
            continue;
        }
        s.block.shadow[i][0] = static_cast<float>(s.localSlices);
        if (l.type == LightType::Point) {
            for (const Mat4& m : PointShadowMatrices(l.position, l.range)) s.localViewProj[s.localSlices++] = m;
            LocalBias(kPointFov, l.range, s.block.shadow[i]);
        } else {
            s.localViewProj[s.localSlices++] = SpotShadowMatrix(l.position, dir, l.spotAngle, l.range);
            LocalBias(SpotFov(l.spotAngle), l.range, s.block.shadow[i]);
        }
    }
    return s;
}

std::array<float, kCascades> CascadeSplits(float nearZ, float farZ) {
    const float n = std::max(nearZ, 1e-4f), f = std::max(farZ, n * 1.001f);
    std::array<float, kCascades> out;
    for (int i = 1; i <= kCascades; ++i) {
        const float t = static_cast<float>(i) / kCascades;
        const float growing = n * std::pow(f / n, t), even = n + (f - n) * t;
        out[static_cast<size_t>(i - 1)] = kCascadeMix * growing + (1 - kCascadeMix) * even;
    }
    out[kCascades - 1] = f;
    return out;
}

namespace {

// 正射影のライト行列のテクセルと深度 (回って動くだけなので、各行がその軸のスケールになる)。
void Measure(const Mat4& m, uint32_t mapSize, float* texel, float* depthRange) {
    auto rowLength = [&](int r) { return Length({m.m[0][r], m.m[1][r], m.m[2][r]}); };
    const float width = 2.f / std::max(rowLength(0), 1e-12f), height = 2.f / std::max(rowLength(1), 1e-12f);
    *depthRange = 1.f / std::max(rowLength(2), 1e-12f);
    *texel = std::max(width, height) / static_cast<float>(std::max(mapSize, 1u));
}

}  // namespace

std::optional<Bounds> SunFitBounds(const std::optional<Bounds>& still, const std::optional<Bounds>& moving) {
    if (!moving) return still;
    // 箱の大きさの 16 分の 1 で、2 のべき乗 (少なくとも 1/4): 中でものが動いている間は同じ。
    auto stepFor = [](const Bounds& b) { return std::exp2(std::ceil(std::log2(std::max(Length(b.max - b.min) / 16.f, 0.25f)))); };
    if (!still) {
        const float step = stepFor(*moving);
        return Bounds{{std::floor(moving->min.x / step) * step, std::floor(moving->min.y / step) * step, std::floor(moving->min.z / step) * step},
                      {std::ceil(moving->max.x / step) * step, std::ceil(moving->max.y / step) * step, std::ceil(moving->max.z / step) * step}};
    }
    const float step = stepFor(*still);
    auto low = [&](float s, float m) { return m >= s ? s : s - std::ceil((s - m) / step) * step; };
    auto high = [&](float s, float m) { return m <= s ? s : s + std::ceil((m - s) / step) * step; };
    return Bounds{{low(still->min.x, moving->min.x), low(still->min.y, moving->min.y), low(still->min.z, moving->min.z)},
                  {high(still->max.x, moving->max.x), high(still->max.y, moving->max.y), high(still->max.z, moving->max.z)}};
}

SunShadowPlan PlanSunShadows(Vec3 direction, const Bounds& casters, const Mat4& view, const Mat4& projection, uint32_t mapSize) {
    SunShadowPlan plan;
    const Vec3 dir = DirectionOr(direction, {0, -1, 0});
    auto single = [&] {
        plan.count = 1;
        plan.viewProj[0] = DirectionalShadowMatrix(dir, casters);
        plan.splitFar[0] = 1e30f;
        Measure(plan.viewProj[0], mapSize, &plan.texel[0], &plan.depthRange[0]);
        return plan;
    };
    if (Length(casters.max - casters.min) * 0.5f <= kSingleMapRadius) return single();

    // カメラが見るもの (ビュー空間: 目が 0 で -z の向きを見る) と、そのニア面とファー面が目の前のどれだけ先に
    // あるか。各カスケードの球はそこで、射影だけから測る: カメラがどちらを向いても同じ数になる
    // (2026-11-19: ワールドで測っていたとき、球の大きさの丸めがカメラの角度で入れ替わって、影がちらついた)。
    const auto toWorld = Inverse(view);
    const auto corners = FrustumCorners(projection);
    if (!toWorld || !corners) return single();
    const float d0 = (*corners)[0].z, d1 = (*corners)[4].z;  // (左手系: 目の前は +z)
    const float reach = std::min(d1, kShadowDistance);
    if (!(d1 > d0) || !(reach > d0 + 1e-3f)) return single();
    auto at = [&](size_t edge, float d) {  // 視界の端の、距離 d での点 (ビュー空間)
        const Vec3 a = (*corners)[edge], b = (*corners)[edge + 4];
        return a + (b - a) * ((d - d0) / (d1 - d0));
    };

    // ライトの回転 (動かさない: カスケードはその中で、テクセル単位で動かす)。
    const Mat4 turn = LookAt({0, 0, 0}, dir, UpFor(dir));
    float casterNear = 1e30f;  // キャスターの、ライトに一番近い側 (ビュー空間は +z の向きを見る: z が小さい方)
    for (int i = 0; i < 8; ++i) {
        const Vec3 p = TransformPoint(turn, {(i & 1) ? casters.max.x : casters.min.x, (i & 2) ? casters.max.y : casters.min.y,
                                             (i & 4) ? casters.max.z : casters.min.z});
        casterNear = std::min(casterNear, p.z);
    }
    const auto splits = CascadeSplits(d0, reach);
    float start = d0;
    plan.count = kCascades;
    for (size_t c = 0; c < static_cast<size_t>(kCascades); ++c) {
        const float end = splits[c];
        Vec3 pts[8];
        for (size_t e = 0; e < 4; ++e) {
            pts[e] = at(e, start);
            pts[e + 4] = at(e, end);
        }
        Vec3 center{0, 0, 0};
        for (const Vec3& p : pts) center = center + p * 0.125f;
        float radius = 0;
        for (const Vec3& p : pts) radius = std::max(radius, Length(p - center));
        radius = std::ceil(radius * 16.f) / 16.f + 0.01f;  // (少し余裕を、段階で)
        Vec3 lc = TransformPoint(turn, TransformPoint(*toWorld, center));
        const float texel = radius * 2.f / static_cast<float>(std::max(mapSize, 1u));
        lc.x = std::floor(lc.x / texel) * texel;
        lc.y = std::floor(lc.y / texel) * texel;
        // その球に十分な深さで、そこに影を落とす全てのためにライトの方へ。
        const float pad = radius * 0.02f + 0.01f;
        const float nearZ = std::min(lc.z - radius, casterNear) - pad, farZ = lc.z + radius + pad;
        plan.viewProj[c] = Orthographic(lc.x - radius, lc.x + radius, lc.y - radius, lc.y + radius, nearZ, farZ) * turn;
        plan.splitFar[c] = end;
        plan.texel[c] = texel;
        plan.depthRange[c] = farZ - nearZ;
        start = end;
    }
    return plan;
}

CoverPlan PlanCover(Vec3 eye, Vec3 direction) {
    const Vec3 d = DirectionOr(direction, {0, -1, 0});
    // 横断する向き: それに直角な 2 つの軸 (真っすぐ落ちるときは最初のレベル)。
    const Vec3 a = Normalize(std::fabs(d.z) < 0.99f ? Cross(d, {0, 0, 1}) : Cross(d, {1, 0, 0}));
    const Vec3 b = Cross(a, d);
    // 真ん中: 目を含む kCoverStep の段の真ん中 (目からどの縁までも kCoverReach 以上)。
    const float u = (std::floor(Dot(eye, a) / kCoverStep) + 0.5f) * kCoverStep, v = (std::floor(Dot(eye, b) / kCoverStep) + 0.5f) * kCoverStep;
    const float start = std::floor((Dot(eye, d) - kCoverAbove) / 4.f) * 4.f;  // (段階で: 目が上下に揺れても保つ)
    const float half = kCoverSide * 0.5f;
    CoverPlan c;
    c.range = kCoverDepth;
    Mat4& m = c.viewProj;
    m = Mat4{};
    const Vec3 rows[3] = {a * (1 / half), b * (1 / half), d * (1 / c.range)};
    const float ends[3] = {-u / half, -v / half, -start / c.range};
    for (int r = 0; r < 3; ++r) {
        m.m[0][r] = rows[r].x;
        m.m[1][r] = rows[r].y;
        m.m[2][r] = rows[r].z;
        m.m[3][r] = ends[r];
    }
    return c;
}

}  // namespace rm::space3d
