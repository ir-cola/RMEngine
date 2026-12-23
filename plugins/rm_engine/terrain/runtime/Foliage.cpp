#include "rm_engine/terrain/runtime/Foliage.h"

#include "base/Json.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>

namespace rm::terrain {

std::optional<FoliageFile> ReadFoliageFile(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kFoliageKind) {
        if (error) *error = "草木の種類のファイルではありません";
        return std::nullopt;
    }
    if (const json::Value* f = v->Find("format"); f && f->AsInt() > kFoliageFormat) {
        if (error) *error = std::format("新しい版で作った草木の種類です (形式 {} / この版は {} まで)", f->AsInt(), kFoliageFormat);
        return std::nullopt;
    }
    FoliageFile out;
    reflect::Unknowns u;
    reflect::Load(out, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return out;
}

std::string WriteFoliageFile(const FoliageFile& file, const reflect::Unknowns* unknowns) {
    FoliageFile out = file;
    out.kind = kFoliageKind;
    return json::Write(reflect::Save(out, unknowns));
}

int ChunkFoliageSlot(const TerrainChunk& c, int id) {
    for (size_t i = 0; i < c.foliage.size(); ++i) {
        if (c.foliage[i] == id) return static_cast<int>(i);
    }
    return -1;
}

int EnsureChunkFoliage(TerrainChunk& c, int id) {
    if (const int k = ChunkFoliageSlot(c, id); k >= 0) return k;
    const size_t n = c.foliage.size(), points = c.heights.size();
    std::vector<uint8_t> next(points * (n + 1), 0);
    for (size_t p = 0; p < points; ++p) std::copy_n(c.density.begin() + static_cast<ptrdiff_t>(p * n), n, next.begin() + static_cast<ptrdiff_t>(p * (n + 1)));
    c.foliage.push_back(id);
    c.density = std::move(next);
    return static_cast<int>(n);
}

void TidyFoliage(TerrainChunk& c) {
    const size_t n = c.foliage.size(), points = c.heights.size();
    if (n == 0 || c.density.size() != points * n) {
        c.foliage.clear();
        c.density.clear();
        return;
    }
    std::vector<size_t> keep;
    for (size_t k = 0; k < n; ++k) {
        for (size_t p = 0; p < points; ++p) {
            if (c.density[p * n + k] != 0) {
                keep.push_back(k);
                break;
            }
        }
    }
    if (keep.size() == n) return;
    std::vector<int> ids;
    std::vector<uint8_t> next(points * keep.size());
    for (const size_t k : keep) ids.push_back(c.foliage[k]);
    for (size_t p = 0; p < points; ++p) {
        for (size_t i = 0; i < keep.size(); ++i) next[p * keep.size() + i] = c.density[p * n + keep[i]];
    }
    c.foliage = std::move(ids);
    c.density = std::move(next);
}

uint8_t PointDensity(const TerrainData& t, int id, int px, int pz) {
    px = std::clamp(px, 0, t.PointsX() - 1);
    pz = std::clamp(pz, 0, t.PointsZ() - 1);
    const TerrainChunk& c = *t.chunks[static_cast<size_t>(t.OwnerOf(px, pz))];
    const int k = ChunkFoliageSlot(c, id);
    if (k < 0) return 0;
    const size_t p = static_cast<size_t>((pz - c.z * kChunkCells) * c.width + (px - c.x * kChunkCells));
    return c.density[p * c.foliage.size() + static_cast<size_t>(k)];
}

float DensityAt(const TerrainData& t, int id, float x, float z) {
    const float s = t.size.cell;
    if (!std::isfinite(x) || !std::isfinite(z) || x < 0 || z < 0 || x > t.Width() || z > t.Depth()) return 0.f;
    const float gx = x / s, gz = z / s;
    const int ix = std::min(static_cast<int>(gx), t.PointsX() - 2), iz = std::min(static_cast<int>(gz), t.PointsZ() - 2);
    const float fx = std::clamp(gx - static_cast<float>(ix), 0.f, 1.f), fz = std::clamp(gz - static_cast<float>(iz), 0.f, 1.f);
    auto d = [&](int i, int j) { return static_cast<float>(PointDensity(t, id, i, j)); };
    const float a = d(ix, iz) + fx * (d(ix + 1, iz) - d(ix, iz));
    const float b = d(ix, iz + 1) + fx * (d(ix + 1, iz + 1) - d(ix, iz + 1));
    return (a + fz * (b - a)) / 255.f;
}

namespace {

// 決まった種の乱数 (splitmix64: 同じ入力でいつも同じ 64 ビット)。
uint64_t Mix(uint64_t v) {
    v += 0x9E3779B97F4A7C15ull;
    v = (v ^ (v >> 30)) * 0xBF58476D1CE4E5B9ull;
    v = (v ^ (v >> 27)) * 0x94D049BB133111EBull;
    return v ^ (v >> 31);
}
uint64_t Hash(int64_t a, int64_t b, int64_t c, uint64_t salt) {
    return Mix(Mix(Mix(static_cast<uint64_t>(a) ^ salt) ^ static_cast<uint64_t>(b)) ^ static_cast<uint64_t>(c));
}
// 乱数の 16 ビットずつを 0..1 に。
float Unit(uint64_t h, int part) { return static_cast<float>((h >> (part * 16)) & 0xFFFF) / 65536.f; }

// 区画 1 つの 1 辺の候補のマスの上限 (間隔が小さすぎても 26 万本まで)。256 (マス 2 m の区画で間隔 0.5 m まで) では
// 芝生のように地面一面を埋める草が作れなかった (2026-12-12)
constexpr int kMaxCandidatesPerSide = 512;

}  // namespace

std::vector<PlantPlace> ScatterChunk(const TerrainData& t, int cx, int cz, int id, const FoliageFile& kind, float amount, int thin) {
    const uint64_t keep = std::numeric_limits<uint64_t>::max() >> (2 * std::clamp(thin, 0, kMaxGrassThin));  // (並びの鍵がここまでの物だけ)
    struct Keyed {
        uint64_t key;
        PlantPlace place;
    };
    std::vector<Keyed> out;
    if (cx < 0 || cz < 0 || cx >= t.size.chunksX || cz >= t.size.chunksZ) return {};
    const int self = cz * t.size.chunksX + cx;
    const float span = t.size.cell * static_cast<float>(kChunkCells);
    const float lo = std::min(kind.scaleMin, kind.scaleMax), hi = std::max(kind.scaleMin, kind.scaleMax);
    const float sink = std::isfinite(kind.sink) ? kind.sink : 0.f;
    constexpr float kTwoPi = 2.f * std::numbers::pi_v<float>;
    // 濃さで生やす: まわり 3 x 3 の区画のどれかがこの種類を塗っているときだけ (縁の点の濃さはとなりの区画も持つ)。
    bool painted = false;
    for (int z = std::max(cz - 1, 0); z <= std::min(cz + 1, t.size.chunksZ - 1) && !painted; ++z) {
        for (int x = std::max(cx - 1, 0); x <= std::min(cx + 1, t.size.chunksX - 1) && !painted; ++x) painted = ChunkFoliageSlot(t.Chunk(x, z), id) >= 0;
    }
    if (painted && amount > 0 && std::isfinite(amount)) {
        const float sp = std::max({std::isfinite(kind.spacing) ? kind.spacing : 1.f, 0.05f, span / static_cast<float>(kMaxCandidatesPerSide)});
        const float x0 = static_cast<float>(cx) * span, z0 = static_cast<float>(cz) * span;
        const auto g0x = static_cast<int64_t>(std::floor(x0 / sp)), g1x = static_cast<int64_t>(std::ceil((x0 + span) / sp));
        const auto g0z = static_cast<int64_t>(std::floor(z0 / sp)), g1z = static_cast<int64_t>(std::ceil((z0 + span) / sp));
        for (int64_t gz = g0z; gz < g1z; ++gz) {
            for (int64_t gx = g0x; gx < g1x; ++gx) {
                const uint64_t h = Hash(gx, gz, id, 0x5EEDF0115A6Eull);
                const float x = (static_cast<float>(gx) + Unit(h, 0)) * sp, z = (static_cast<float>(gz) + Unit(h, 1)) * sp;
                if (x < 0 || z < 0 || x > t.Width() || z > t.Depth() || t.ChunkAt(x, z) != self) continue;
                const uint64_t h2 = Mix(h);
                if (h2 > keep) continue;
                if (Unit(h, 2) >= DensityAt(t, id, x, z) * amount) continue;
                const std::optional<float> y = HeightAt(t, x, z);
                if (!y) continue;  // (穴)
                PlantPlace p{x, *y - sink, z, kind.randomYaw ? Unit(h2, 0) * kTwoPi : 0.f, lo + (hi - lo) * Unit(h2, 1)};
                out.push_back({h2, p});
            }
        }
    }
    // 1 本ずつ置いたもの (向き・大きさは置いたときのまま)。
    for (const Plant& pl : t.Chunk(cx, cz).plants) {
        if (pl.id != id) continue;
        const uint64_t key = Hash(std::bit_cast<uint32_t>(pl.x), std::bit_cast<uint32_t>(pl.z), id, 0x91A47ull);
        if (key > keep) continue;
        const std::optional<float> y = HeightAt(t, pl.x, pl.z);
        if (!y) continue;
        out.push_back({key, PlantPlace{pl.x, *y - sink, pl.z, pl.yaw, pl.scale}});
    }
    std::sort(out.begin(), out.end(), [](const Keyed& a, const Keyed& b) { return a.key < b.key; });
    std::vector<PlantPlace> places;
    places.reserve(out.size());
    for (const Keyed& k : out) places.push_back(k.place);
    return places;
}

uint32_t FarCount(uint32_t total, float distance, float drawDistance) {
    if (!(drawDistance > 0) || !(distance < drawDistance)) return 0;
    const float half = 0.5f * drawDistance;
    if (distance <= half) return total;
    const float keep = (drawDistance - distance) / half;  // 1 (半分) .. 0 (描く距離)
    return std::min(total, static_cast<uint32_t>(std::ceil(static_cast<float>(total) * keep)));
}

int GrassLodBlades(int blades, int lod, GrassBladeCut cut) {
    blades = std::max(blades, 1);
    if (cut == GrassBladeCut::None || lod <= 0) return blades;
    const int shift = (lod == 1 ? 1 : 2) + (cut == GrassBladeCut::More ? 1 : 0);
    return std::max(1, blades >> shift);
}

float GrassLodWiden(int blades, int fewer) {
    if (blades <= 0 || fewer <= 0 || fewer >= blades) return 1.f;
    return std::sqrt(static_cast<float>(blades) / static_cast<float>(fewer));
}

int GrassThinLevel(float distance, float from) {
    if (!(from > 0) || !(distance >= from)) return 0;
    int level = 1;
    for (float at = from * 2; level < kMaxGrassThin && distance >= at; at *= 2) ++level;
    return level;
}

uint32_t ThinCount(uint32_t total, int levels) {
    const int shift = 2 * std::clamp(levels, 0, kMaxGrassThin);
    return static_cast<uint32_t>((static_cast<uint64_t>(total) + (1ull << shift) - 1) >> shift);
}

space3d::MeshData GrassTuftMesh(float width, float height, int blades, int segments, float thickness, float spread) {
    space3d::MeshData m;
    if (!(width > 0) || !(height > 0) || !std::isfinite(width) || !std::isfinite(height) || blades <= 0 || segments <= 0) return m;
    blades = std::min(blades, kMaxBlades);
    segments = std::min(segments, kMaxBladeSegments);
    thickness = std::isfinite(thickness) ? std::clamp(thickness, 0.1f, 3.f) : 1.f;
    constexpr float kGolden = 2.3999632f;  // 黄金角 (ラジアン): 何枚でも束のまわりに偏らず並ぶ
    constexpr float kTwoPi = 2.f * std::numbers::pi_v<float>;
    spread = std::isfinite(spread) ? std::max(spread, 1.f) : 1.f;
    const float half = 0.5f * width, widen = std::pow(spread, 1.7f);  // (束が 1 / spread^2 に減る分を、葉の幅でほぼ埋める)
    m.vertices.reserve(static_cast<size_t>(blades) * (2 * segments + 1));
    m.indices.reserve(static_cast<size_t>(blades) * (2 * segments - 1) * 3);
    for (int b = 0; b < blades; ++b) {
        const uint64_t h = Hash(b, 0, 0, 0x6B1ADE5ull), h2 = Mix(h);
        // 根元は真ん中の近く (束の広がりの 3 割まで)。葉は外へ傾き、先ほど曲がる (傾きは束の広がりと葉の高さの 9 割まで)。
        const float around = static_cast<float>(b) * kGolden + 0.6f * Unit(h, 0);
        const Vec2 out{std::cos(around), std::sin(around)};
        const float rootAngle = Unit(h, 1) * kTwoPi, rootR = half * 0.3f * std::sqrt(Unit(h, 2));
        const float rootAt = spread > 1.f ? half * spread * std::sqrt(Unit(h, 2)) : rootR;  // (粗い草: 円いっぱいに散らす)
        const float tall = height * (b == 0 ? 1.f : 0.55f + 0.45f * Unit(h, 3));  // (1 枚目が一番高い: 束の高さ = height)
        const float lean = std::min(half - rootR, 0.9f * tall) * (0.3f + 0.7f * Unit(h2, 0));
        const float arc = std::clamp(lean / tall, 0.f, 0.9f);  // 傾くほど先が寝る (高さの増え方が上で減る)
        const float sideAngle = around + 0.5f * std::numbers::pi_v<float> + (Unit(h2, 1) - 0.5f) * 0.9f;  // 葉の幅の向き (少しねじる)
        const Vec3 side{std::cos(sideAngle), 0, std::sin(sideAngle)};
        const float halfWidth = std::max(height * 0.035f, width * 0.012f) * (0.75f + 0.5f * Unit(h2, 2)) * thickness * widen;
        const float u = (static_cast<float>((h2 >> 48) % kBladeTints) + 0.5f) / static_cast<float>(kBladeTints);
        const Vec3 root{std::cos(rootAngle) * rootAt, 0, std::sin(rootAngle) * rootAt};
        // 葉の高さ t (0 根元 .. 1 先) の所: 外へ lean x t^2、上へ tall x ((1 + arc) t - arc t^2) (t = 1 でちょうど tall)。
        auto at = [&](float t) {
            return Vec3{root.x + out.x * lean * t * t, tall * ((1 + arc) * t - arc * t * t), root.z + out.y * lean * t * t};
        };
        auto normalAt = [&](float t) {
            const float o = 2 * lean * t, up = tall * ((1 + arc) - 2 * arc * t);  // 葉の伸びる向き (外 o・上 up)
            const Vec3 along{out.x * o, up, out.y * o};
            Vec3 n = space3d::Normalize(space3d::Cross(along, side));  // 葉の面に垂直
            if (n.y < 0) n = {-n.x, -n.y, -n.z};
            return space3d::Normalize(Vec3{n.x * 0.6f, n.y * 0.6f + 0.8f, n.z * 0.6f});  // 上へ寄せる
        };
        const auto base = static_cast<uint32_t>(m.vertices.size());
        for (int k = 0; k < segments; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(segments);
            const float w = halfWidth * (1 - std::pow(t, 1.4f));  // 根元が太く、先へ細る
            const Vec3 c = at(t), n = normalAt(t);
            m.vertices.push_back({{c.x - side.x * w, c.y, c.z - side.z * w}, n, {u, 1 - t}});
            m.vertices.push_back({{c.x + side.x * w, c.y, c.z + side.z * w}, n, {u, 1 - t}});
        }
        m.vertices.push_back({at(1.f), normalAt(1.f), {u, 0.f}});  // 先 (1 点)
        for (int k = 0; k + 1 < segments; ++k) {
            const uint32_t l0 = base + 2 * static_cast<uint32_t>(k), r0 = l0 + 1, l1 = l0 + 2, r1 = l0 + 3;
            m.indices.insert(m.indices.end(), {l0, r0, l1, r0, r1, l1});
        }
        const uint32_t last = base + 2 * static_cast<uint32_t>(segments - 1);
        m.indices.insert(m.indices.end(), {last, last + 1, last + 2});
    }
    m.parts = {space3d::MeshPart{0, static_cast<uint32_t>(m.indices.size()), 0}};
    space3d::ComputeBounds(m);
    return m;
}

std::vector<uint8_t> GrassBladePixels() {
    std::vector<uint8_t> px(static_cast<size_t>(kBladeTints) * kBladeRows * 4);
    auto byte = [](float linear) { return static_cast<uint8_t>(std::lround(std::clamp(space3d::LinearToScreen(linear), 0.f, 1.f) * 255.f)); };
    for (int c = 0; c < kBladeTints; ++c) {
        const uint64_t h = Hash(c, 1, 0, 0x71A75ull);
        const float bright = 0.75f + 0.25f * Unit(h, 0);           // 葉ごとの明るさ
        const float yellow = 0.45f * Unit(h, 1) * Unit(h, 1);      // 葉ごとの黄色み (少しの葉だけ強い)
        for (int r = 0; r < kBladeRows; ++r) {
            const float t = 1 - (static_cast<float>(r) + 0.5f) / static_cast<float>(kBladeRows);  // 葉の高さ (0 根元 .. 1 先)
            const float shade = bright * (0.3f + 0.7f * std::pow(t, 0.55f));  // 根元は暗い (ほかの葉の陰)
            const float y = yellow * t;                                         // 先ほど黄色い
            uint8_t* p = &px[(static_cast<size_t>(r) * kBladeTints + static_cast<size_t>(c)) * 4];
            p[0] = byte(shade);
            p[1] = byte(shade * (1 - 0.1f * y));
            p[2] = byte(shade * (1 - 0.7f * y));
            p[3] = 255;
        }
    }
    return px;
}

Vec3 PlantTint(float x, float z, float strength) {
    const float s = std::isfinite(strength) ? std::clamp(strength, 0.f, 1.f) : 0.f;
    if (s <= 0) return {1, 1, 1};
    const uint64_t h = Hash(std::bit_cast<uint32_t>(x), std::bit_cast<uint32_t>(z), 0, 0x7147C0102ull);
    const float light = 1 + kTintLight * s * (2 * Unit(h, 0) - 1);  // 明るさ
    const float warm = kTintWarm * s * Unit(h, 1) * Unit(h, 1);      // 黄色み (少しの束だけ強い)
    return {light * (1 + 0.5f * warm), light * (1 + 0.1f * warm), light * (1 - warm)};
}

GrassSway SwayOf(Vec2 wind, float sway) {
    GrassSway out;
    sway = std::isfinite(sway) ? std::clamp(sway, 0.f, 1.f) : 0.f;
    if (sway <= 0) return out;
    const float speed = std::isfinite(wind.x) && std::isfinite(wind.y) ? std::sqrt(wind.x * wind.x + wind.y * wind.y) : 0.f;
    const float t = std::min(speed / kWindFull, 1.f);
    const float strength = sway * (0.12f + 0.38f * t);
    const Vec2 dir = speed > 0.05f ? Vec2{wind.x / speed, wind.y / speed} : Vec2{0.70710678f, 0.70710678f};
    out.bend = {dir.x * strength, dir.y * strength};
    out.speed = 0.35f + 0.9f * t;
    return out;
}

Vec2 GrassWind(Vec2 weather, float speed, float directionDegrees) {
    if (std::isfinite(weather.x) && std::isfinite(weather.y) && weather.x * weather.x + weather.y * weather.y > 0.05f * 0.05f) return weather;
    if (!std::isfinite(speed) || !(speed > 0) || !std::isfinite(directionDegrees)) return {0, 0};
    speed = std::min(speed, 100.f);
    const float a = directionDegrees * (std::numbers::pi_v<float> / 180.f);
    return {std::sin(a) * speed, std::cos(a) * speed};
}

space3d::Mat4 PlantMatrix(const PlantPlace& p) {
    const float c = std::cos(p.yaw), s = std::sin(p.yaw), k = p.scale;
    space3d::Mat4 m;
    m.m[0][0] = c * k;
    m.m[0][2] = -s * k;
    m.m[1][1] = k;
    m.m[2][0] = s * k;
    m.m[2][2] = c * k;
    m.m[3][0] = p.x;
    m.m[3][1] = p.y;
    m.m[3][2] = p.z;
    return m;
}

std::optional<int> AddFoliage(TerrainData& t, const AssetRef& kind) {
    if (t.foliage.size() >= static_cast<size_t>(kMaxFoliage)) return std::nullopt;
    int id = 0;
    for (const TerrainFoliage& f : t.foliage) id = std::max(id, f.id);
    TerrainFoliage f;
    f.id = id + 1;
    f.kind = kind;
    t.foliage.push_back(std::move(f));
    return id + 1;
}

bool RemoveFoliage(TerrainData& t, int id) {
    const int index = t.FoliageIndex(id);
    if (index < 0) return false;
    t.foliage.erase(t.foliage.begin() + index);
    for (auto& slot : t.chunks) {
        const bool painted = ChunkFoliageSlot(*slot, id) >= 0;
        const bool placed = std::any_of(slot->plants.begin(), slot->plants.end(), [&](const Plant& p) { return p.id == id; });
        if (!painted && !placed) continue;
        auto c = std::make_shared<TerrainChunk>(*slot);
        if (painted) {
            const int k = ChunkFoliageSlot(*c, id);
            const size_t n = c->foliage.size();
            for (size_t p = 0; p < c->heights.size(); ++p) c->density[p * n + static_cast<size_t>(k)] = 0;
            TidyFoliage(*c);
        }
        std::erase_if(c->plants, [&](const Plant& p) { return p.id == id; });
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    return true;
}

}  // namespace rm::terrain
