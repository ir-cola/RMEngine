// 地形 (plugins/rm_engine/terrain、docs/TERRAIN.md 5): .rmterrain の往復 (バイト一致・知らないキー)・壊れたファイル
// (base64・区画の数と大きさ・新しい版)・区画が点を 1 つずつ持つこと (端の区画)・HeightAt / NormalAt と区画のメッシュの
// 三角形が同じこと・見本の起伏・焼いた形の往復 (知らないチャンクを飛ばす)。
// 段階 2: 穴 (往復・メッシュ・HeightAt・焼いた形)・Raycast・筆 (重み・判子の場所・上げる / 下げる / ならす / 平ら / 穴・
// 切り詰め・触った区画だけ替える)・区画を詰めたバイト列・区画を足す・高さの範囲・メッシュの印・置き場 (TerrainStore)。

#include "Test.h"

#include "base/Base64.h"
#include "base/Json.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::terrain;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// 点 (px, pz) の高さを `height` で決めた地形 (16 ビットに丸めた値で持つ: ファイルと同じ)。
TerrainData MakeTerrain(const TerrainSize& size, const std::function<float(int px, int pz)>& height) {
    TerrainData t = NewTerrain(size, "土");
    for (auto& slot : t.chunks) {
        auto c = std::make_shared<TerrainChunk>(*slot);
        for (int j = 0; j < c->depth; ++j) {
            for (int i = 0; i < c->width; ++i) {
                const float h = height(c->x * kChunkCells + i, c->z * kChunkCells + j);
                c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(h, size.low, size.high), size.low, size.high);
            }
        }
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    return t;
}

TerrainData Bumpy(const TerrainSize& size) {
    return MakeTerrain(size, [](int px, int pz) { return 5.f * std::sin(static_cast<float>(px) * 0.37f) + 3.f * std::cos(static_cast<float>(pz) * 0.21f) + 0.05f * static_cast<float>(px * pz % 17); });
}

bool SameHeights(const TerrainData& a, const TerrainData& b) {
    if (a.chunks.size() != b.chunks.size()) return false;
    for (size_t i = 0; i < a.chunks.size(); ++i) {
        if (a.chunks[i]->heights != b.chunks[i]->heights || a.chunks[i]->width != b.chunks[i]->width) return false;
    }
    return true;
}

// 区画のメッシュの三角形のうち、区画の中の (x, z) を含むものの面の上の高さ。
std::optional<float> MeshHeight(const space3d::MeshData& m, float x, float z) {
    for (size_t k = 0; k + 2 < m.indices.size(); k += 3) {
        const Vec3 a = m.vertices[m.indices[k]].position, b = m.vertices[m.indices[k + 1]].position, c = m.vertices[m.indices[k + 2]].position;
        const float d = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
        if (std::fabs(d) < 1e-9f) continue;
        const float wa = ((b.z - c.z) * (x - c.x) + (c.x - b.x) * (z - c.z)) / d;
        const float wb = ((c.z - a.z) * (x - c.x) + (a.x - c.x) * (z - c.z)) / d;
        const float wc = 1.f - wa - wb;
        if (wa < -1e-5f || wb < -1e-5f || wc < -1e-5f) continue;
        return wa * a.y + wb * b.y + wc * c.y;
    }
    return std::nullopt;
}

}  // namespace

RM_TEST(Terrain_FileRoundTripIsByteIdentical) {
    const TerrainData t = Bumpy({1.f, 2, 3, -10.f, 30.f});
    const std::string text = WriteTerrainFile(EncodeTerrain(t));
    std::string err;
    const auto file = ReadTerrainFile(text, &err);
    CHECK(file.has_value());
    if (!file) return;
    CHECK(file->chunksX == 2 && file->chunksZ == 3 && file->chunks.size() == 6 && file->layers.size() == 1);
    CHECK(WriteTerrainFile(*file) == text);
    const auto back = DecodeTerrain(*file, &err);
    CHECK(back && SameHeights(*back, t));
    // 解いて作り直しても同じ文字 (16 ビットの値が変わらない)。
    CHECK(back && WriteTerrainFile(EncodeTerrain(*back)) == text);
    // ReadTerrain は JSON を読む。
    const auto read = ReadTerrain(text, &err);
    CHECK(read && SameHeights(*read, t));
}

RM_TEST(Terrain_UnknownKeysAreWrittenBack) {
    auto doc = json::Parse(WriteTerrainFile(EncodeTerrain(Bumpy({1.f, 1, 1, -10.f, 30.f}))));
    CHECK(doc.has_value());
    if (!doc) return;
    doc->Set("future", 7);
    json::Value layer = doc->Get("layers").Items()[0];
    layer.Set("glow", true);
    json::Value layers = json::Value::MakeArray();
    layers.Push(layer);
    doc->Set("layers", layers);
    json::Value chunk = doc->Get("chunks").Items()[0];
    chunk.Set("holes", "0*4225");
    json::Value chunks = json::Value::MakeArray();
    chunks.Push(chunk);
    doc->Set("chunks", chunks);
    const std::string text = json::Write(*doc);
    reflect::Unknowns u;
    std::string err;
    const auto file = ReadTerrainFile(text, &err, &u);
    CHECK(file && !u.Empty());
    if (!file) return;
    const std::string again = WriteTerrainFile(*file, &u);
    CHECK(again.find("\"future\"") != std::string::npos && again.find("\"glow\"") != std::string::npos && again.find("\"holes\"") != std::string::npos);
    CHECK(DecodeTerrain(*file, &err).has_value());
}

RM_TEST(Terrain_BrokenFilesAreRefused) {
    const TerrainFile good = EncodeTerrain(Bumpy({1.f, 2, 2, -10.f, 30.f}));
    std::string err;
    CHECK(DecodeTerrain(good, &err).has_value());
    {  // base64 でない
        TerrainFile f = good;
        f.chunks[1].heights = "@@@@";
        CHECK(!DecodeTerrain(f, &err) && err.find("base64") != std::string::npos);
    }
    {  // 高さの数が区画と合わない (端でない区画に 65 x 65 点)
        TerrainFile f = good;
        f.chunks[0].heights = EncodeBase64(std::string(65 * 65 * 2, '\0'));
        CHECK(!DecodeTerrain(f, &err) && err.find("数が合いません") != std::string::npos);
    }
    {  // 区画が足りない・2 つある・外にある
        TerrainFile f = good;
        f.chunks.pop_back();
        CHECK(!DecodeTerrain(f, &err) && err.find("ありません") != std::string::npos);
        f.chunks.push_back(f.chunks.front());
        CHECK(!DecodeTerrain(f, &err) && err.find("2 つ") != std::string::npos);
        f.chunks.back().x = 5;
        CHECK(!DecodeTerrain(f, &err) && err.find("外") != std::string::npos);
    }
    {  // 大きさの決まり
        CHECK(SizeProblem({1.f, 128, 128, -100.f, 400.f}) == std::nullopt);
        CHECK(SizeProblem({1.f, 129, 1, -100.f, 400.f}).has_value());  // 1 辺 8192 マスを超える (段階 10)
        CHECK(SizeProblem({0.05f, 1, 1, -100.f, 400.f}).has_value());
        CHECK(SizeProblem({9.f, 1, 1, -100.f, 400.f}).has_value());
        CHECK(SizeProblem({1.f, 1, 1, 10.f, 10.f}).has_value());
    }
    // 地形のファイルでない・新しい版・JSON でない。
    CHECK(!ReadTerrainFile(R"({"kind": "rm_engine.material"})", &err));
    CHECK(!ReadTerrainFile(R"({"kind": "rm_engine.terrain", "format": 3})", &err) && err.find("新しい版") != std::string::npos);
    CHECK(!ReadTerrainFile("{broken", &err));
    CHECK(!ReadTerrain("RMTERR", &err));
}

RM_TEST(Terrain_EachPointHasOneOwner) {
    const TerrainSize size{0.5f, 3, 2, -10.f, 30.f};
    const TerrainData t = MakeTerrain(size, [](int px, int pz) { return static_cast<float>(px) * 0.01f + static_cast<float>(pz) * 0.1f; });
    CHECK(t.PointsX() == 3 * 64 + 1 && t.PointsZ() == 2 * 64 + 1);
    size_t owned = 0;
    for (const auto& c : t.chunks) {
        CHECK(c->width == (c->x == 2 ? 65 : 64) && c->depth == (c->z == 1 ? 65 : 64));
        owned += c->heights.size();
    }
    CHECK(owned == static_cast<size_t>(t.PointsX() * t.PointsZ()));
    // どの点も持ち主から同じ値で読める (区画の境目と東・北の端も)。
    for (int pz : {0, 63, 64, 65, 128}) {
        for (int px : {0, 63, 64, 127, 128, 192}) CHECK(Near(t.Point(px, pz), static_cast<float>(px) * 0.01f + static_cast<float>(pz) * 0.1f, 2e-3f));
    }
    CHECK(Near(t.Width(), 96.f) && Near(t.Depth(), 64.f));
}

RM_TEST(Terrain_HeightAtMatchesTheMeshTriangles) {
    const TerrainData t = Bumpy({2.f, 2, 2, -20.f, 40.f});
    for (int cz = 0; cz < 2; ++cz) {
        for (int cx = 0; cx < 2; ++cx) {
            const space3d::MeshData m = ChunkMesh(t, cx, cz);
            CHECK(m.vertices.size() == 65u * 65u && m.indices.size() == 64u * 64u * 6u && m.parts.size() == 1);
            const Vec3 corner = ChunkCorner(t, cx, cz);
            // 頂点は点の高さ。UV は地形全体の中の場所。
            for (size_t v = 0; v < m.vertices.size(); v += 97) {
                const auto& mv = m.vertices[v];
                const int px = cx * 64 + static_cast<int>(v % 65), pz = cz * 64 + static_cast<int>(v / 65);
                CHECK(Near(mv.position.y, t.Point(px, pz), 1e-5f));
                CHECK(Near(mv.uv.x, static_cast<float>(px) / 128.f, 1e-5f) && Near(mv.uv.y, static_cast<float>(pz) / 128.f, 1e-5f));
                CHECK(mv.normal.y > 0);
            }
            // 三角形の表は上。
            const Vec3 a = m.vertices[m.indices[0]].position, b = m.vertices[m.indices[1]].position, c = m.vertices[m.indices[2]].position;
            const float up = (b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z);
            CHECK(up > 0);
            // 区画の中の場所 (マスの中の対角線のどちら側も): メッシュの三角形の面の高さ = HeightAt。
            for (int k = 0; k < 40; ++k) {
                const float lx = std::fmod(static_cast<float>(k) * 13.37f + 0.3f, 128.f), lz = std::fmod(static_cast<float>(k) * 7.91f + 0.7f, 128.f);
                const auto mh = MeshHeight(m, lx, lz);
                const auto h = HeightAt(t, corner.x + lx, corner.z + lz);
                CHECK(mh && h && Near(*mh, *h, 1e-3f));
            }
        }
    }
    // 端: 東と北の端の上は地形の中、その外は無い。
    CHECK(HeightAt(t, t.Width(), t.Depth()).has_value());
    CHECK(Near(*HeightAt(t, t.Width(), t.Depth()), t.Point(128, 128), 1e-5f));
    CHECK(!HeightAt(t, -0.01f, 5.f) && !HeightAt(t, 5.f, t.Depth() + 0.01f) && !HeightAt(t, NAN, 1.f));
}

RM_TEST(Terrain_NormalAtFollowsTheSlope) {
    // 高さ = x x 0.5 (マス 1 m): 法線は (-0.5, 1, 0) の向き。
    const TerrainData t = MakeTerrain({1.f, 1, 1, -100.f, 400.f}, [](int px, int) { return static_cast<float>(px) * 0.5f; });
    const auto n = NormalAt(t, 10.3f, 20.6f);
    const float len = std::sqrt(1.25f);
    CHECK(n && Near(n->x, -0.5f / len, 1e-2f) && Near(n->y, 1.f / len, 1e-2f) && Near(n->z, 0.f, 1e-2f));  // (16 ビットの丸めの分)
    CHECK(HeightAt(t, 10.25f, 3.f) && Near(*HeightAt(t, 10.25f, 3.f), 5.125f, 2e-2f));
    CHECK(!NormalAt(t, 100.f, 1.f));
}

RM_TEST(Terrain_NewTerrainHasHillsAndIsTheSameEveryTime) {
    const TerrainData a = NewTerrain({}, "土"), b = NewTerrain({}, "土");
    CHECK(SameHeights(a, b));
    CHECK(a.size.chunksX == 8 && a.size.chunksZ == 8 && Near(a.Width(), 512.f) && a.layers.size() == 1 && a.layers[0].name == "土");
    float lo = 1e9f, hi = -1e9f;
    for (const auto& c : a.chunks) {
        for (const float h : c->heights) lo = std::min(lo, h), hi = std::max(hi, h);
    }
    CHECK(hi - lo > 30.f && hi < a.size.high && lo > a.size.low);
    CHECK(std::fabs(*HeightAt(a, 256.f, 256.f)) < 1.f);  // 真ん中はほぼ 0 m
}

RM_TEST(Terrain_BakedRoundTripSkipsUnknownChunks) {
    TerrainData t = Bumpy({1.f, 2, 1, -10.f, 30.f});
    t.layers[0].material.guid = "0123456789abcdef0123456789abcdef";
    t.layers[0].tile = 6.f;
    const std::string baked = WriteBakedTerrain(t);
    CHECK(IsBakedTerrain(baked) && !IsBakedTerrain(WriteTerrainFile(EncodeTerrain(t))));
    std::string err;
    const auto back = ReadBakedTerrain(baked, &err);
    CHECK(back && SameHeights(*back, t) && back->layers.size() == 1 && back->layers[0].material == t.layers[0].material && back->layers[0].tile == 6.f &&
          back->layers[0].name == "土");
    CHECK(ReadTerrain(baked, &err).has_value());
    // 知らないチャンク (後の版の GRAS など) は飛ばす。
    std::string more = baked;
    const char unknown[] = {'G', 'R', 'A', 'S', 3, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3};
    more.append(unknown, sizeof(unknown));
    CHECK(ReadBakedTerrain(more, &err).has_value());
    // 途中で切れた・新しい版・区画が足りない。
    CHECK(!ReadBakedTerrain(baked.substr(0, baked.size() - 3), &err));
    std::string newer = baked;
    newer[8] = 9;
    CHECK(!ReadBakedTerrain(newer, &err) && err.find("新しい版") != std::string::npos);
    TerrainData half = t;
    half.chunks.pop_back();
    CHECK(!ReadBakedTerrain(WriteBakedTerrain(half), &err));
    // TERR が 2 つ (頭の 12 バイトの後ろをもう一度つなぐ): 2 つ目で大きさを変えさせない。
    CHECK(!ReadBakedTerrain(baked + baked.substr(12), &err) && err.find("TERR が 2 つ") != std::string::npos);
}

RM_TEST(Terrain_QuantizeClampsToTheRange) {
    CHECK(Quantize(-1000.f, -100.f, 400.f) == 0 && Quantize(1000.f, -100.f, 400.f) == 65535);
    CHECK(Near(Dequantize(Quantize(12.345f, -100.f, 400.f), -100.f, 400.f), 12.345f, 0.004f));
    CHECK(Quantize(NAN, -100.f, 400.f) == 0);
}

// --- 段階 2: 穴・光線・筆・区画の詰め方・区画を足す・高さの範囲・置き場 --------------------------------------------

namespace {

// 区画 `index` を写して、点 (区画の中の i, j) に穴をあける (新しい版)。
void Punch(TerrainData& t, std::initializer_list<std::pair<int, int>> points) {
    for (const auto& [px, pz] : points) {
        const int index = t.OwnerOf(px, pz);
        auto c = std::make_shared<TerrainChunk>(*t.chunks[static_cast<size_t>(index)]);
        if (c->holes.empty()) c->holes.assign(c->heights.size(), 0);
        c->holes[static_cast<size_t>((pz - c->z * kChunkCells) * c->width + (px - c->x * kChunkCells))] = 1;
        c->version = NextChunkVersion();
        t.chunks[static_cast<size_t>(index)] = std::move(c);
    }
}

TerrainData Flat(const TerrainSize& size, float h) {
    return MakeTerrain(size, [h](int, int) { return h; });
}

int HoleCount(const TerrainData& t) {
    int n = 0;
    for (int pz = 0; pz < t.PointsZ(); ++pz) {
        for (int px = 0; px < t.PointsX(); ++px) n += t.Hole(px, pz) ? 1 : 0;
    }
    return n;
}

}  // namespace

RM_TEST(Terrain_HolesRoundTripAndRemoveTriangles) {
    TerrainData t = Bumpy({1.f, 2, 1, -10.f, 30.f});
    Punch(t, {{5, 5}, {6, 5}, {64, 10}});  // ((64, 10) は区画 1 の点: 区画 0 のメッシュの縁も消える)
    CHECK(t.Hole(5, 5) && t.Hole(6, 5) && t.Hole(64, 10) && !t.Hole(7, 5) && !t.Hole(-1, 5));
    const TerrainFile f = EncodeTerrain(t);
    CHECK(f.chunks[0].holes.find("1*2") != std::string::npos && !f.chunks[1].holes.empty());
    std::string err;
    const auto back = DecodeTerrain(f, &err);
    CHECK(back && back->Hole(5, 5) && back->Hole(6, 5) && back->Hole(64, 10) && HoleCount(*back) == 3);
    // 穴の無い区画は holes が空 (ファイルも空の文字)。
    TerrainData plain = Bumpy({1.f, 1, 1, -10.f, 30.f});
    CHECK(EncodeTerrain(plain).chunks[0].holes.empty());
    // メッシュ: 角に穴の点を持つ三角形だけ無い (数えて比べる)。
    for (int cx = 0; cx < 2; ++cx) {
        size_t expect = 0;
        for (int j = 0; j < 64; ++j) {
            for (int i = 0; i < 64; ++i) {
                const int px = cx * 64 + i, pz = j;
                const bool h00 = t.Hole(px, pz), h11 = t.Hole(px + 1, pz + 1);
                expect += (!h00 && !h11 && !t.Hole(px + 1, pz)) ? 3 : 0;
                expect += (!h00 && !h11 && !t.Hole(px, pz + 1)) ? 3 : 0;
            }
        }
        CHECK(ChunkMesh(t, cx, 0).indices.size() == expect && expect < 64u * 64u * 6u);
    }
    // HeightAt / NormalAt: 穴の三角形の上は無い。離れた所はある。
    CHECK(!HeightAt(t, 5.5f, 5.2f) && !NormalAt(t, 5.5f, 5.2f) && !HeightAt(t, 4.2f, 4.8f));
    CHECK(HeightAt(t, 20.5f, 30.5f).has_value());
    // 焼いた形にも穴が入る。
    const auto baked = ReadBakedTerrain(WriteBakedTerrain(t), &err);
    CHECK(baked && baked->Hole(5, 5) && baked->Hole(64, 10) && HoleCount(*baked) == 3 && SameHeights(*baked, t));
    CHECK(ReadBakedTerrain(WriteBakedTerrain(plain), &err).has_value());
}

RM_TEST(Terrain_RaycastHitsTheDrawnTriangles) {
    TerrainData t = Bumpy({1.f, 2, 2, -10.f, 30.f});
    // 真下へ: 当たった高さ = HeightAt。
    for (int k = 0; k < 30; ++k) {
        const float x = std::fmod(static_cast<float>(k) * 9.13f + 0.37f, 128.f), z = std::fmod(static_cast<float>(k) * 5.71f + 0.61f, 128.f);
        const auto hit = Raycast(t, {x, 50.f, z}, {0, -1, 0});
        const auto h = HeightAt(t, x, z);
        CHECK(hit && h && Near(hit->point.y, *h, 1e-3f) && Near(hit->distance, 50.f - *h, 1e-3f) && hit->normal.y > 0);
    }
    // 斜め: 当たった所は地面の上、そこまでの道は地面より上 (一番近い当たり)。
    const Vec3 dirs[] = {{1.f, -0.3f, 0.45f}, {-0.7f, -0.2f, 0.1f}, {0.05f, -0.4f, -1.f}, {0.6f, -0.05f, 0.6f}};
    const Vec3 starts[] = {{-20.f, 40.f, 10.f}, {150.f, 30.f, 60.f}, {64.f, 35.f, 140.f}, {1.f, 12.f, 1.f}};
    int hits = 0;
    for (size_t k = 0; k < std::size(dirs); ++k) {
        const auto hit = Raycast(t, starts[k], dirs[k]);
        if (!hit) continue;
        ++hits;
        const auto h = HeightAt(t, hit->point.x, hit->point.z);
        CHECK(h && Near(hit->point.y, *h, 2e-3f));
        const float len = std::sqrt(dirs[k].x * dirs[k].x + dirs[k].y * dirs[k].y + dirs[k].z * dirs[k].z);
        for (float d = 0; d < hit->distance - 0.05f; d += 0.25f) {
            const Vec3 p{starts[k].x + dirs[k].x / len * d, starts[k].y + dirs[k].y / len * d, starts[k].z + dirs[k].z / len * d};
            const auto g = HeightAt(t, p.x, p.z);
            CHECK(!g || p.y >= *g - 1e-3f);
        }
    }
    CHECK(hits >= 3);
    // 外れる: 地形の外・上向き・届かない。
    CHECK(!Raycast(t, {-5.f, 50.f, -5.f}, {0, -1, 0}) && !Raycast(t, {10.f, 50.f, 10.f}, {0, 1, 0}) && !Raycast(t, {10.f, 50.f, 10.f}, {0, -1, 0}, 1.f));
    CHECK(!Raycast(t, {10.f, 50.f, 10.f}, {0, 0, 0}));
    // 穴: 真下の穴は通り抜ける (下には何も無い)。
    Punch(t, {{20, 20}, {21, 20}, {20, 21}, {21, 21}});
    CHECK(!Raycast(t, {20.3f, 50.f, 20.6f}, {0, -1, 0}));
    CHECK(Raycast(t, {30.3f, 50.f, 20.6f}, {0, -1, 0}).has_value());
}

RM_TEST(Terrain_BrushWeightFallsOffSmoothly) {
    BrushSettings b;
    b.radius = 10.f;
    b.soft = 50.f;
    CHECK(BrushWeight(b, 0.f) == 1.f && BrushWeight(b, 5.f) == 1.f && BrushWeight(b, 10.f) == 0.f && BrushWeight(b, 12.f) == 0.f);
    CHECK(Near(BrushWeight(b, 7.5f), 0.5f, 1e-5f));  // 縁の帯の真ん中
    float prev = 1.f;
    for (float d = 0; d <= 10.f; d += 0.25f) {
        const float w = BrushWeight(b, d);
        CHECK(w <= prev + 1e-6f && w >= 0.f && w <= 1.f);
        prev = w;
    }
    b.soft = 0.f;  // くっきり
    CHECK(BrushWeight(b, 9.99f) == 1.f && BrushWeight(b, 10.f) == 0.f);
    b.soft = 100.f;  // 中心からなめらか
    CHECK(Near(BrushWeight(b, 5.f), 0.5f, 1e-5f) && BrushWeight(b, 0.f) == 1.f);
    CHECK(BrushWeight(b, NAN) == 0.f);
}

RM_TEST(Terrain_StrokeStampsDoNotDependOnTheFrameRate) {
    // 1 回で動いても、細かく何回にも分けて動いても、同じ線の上なら判子は同じ場所 (1 m ごと)。
    StrokePath once;
    CHECK(once.Begin({0, 0}).size() == 1);
    const std::vector<Vec2> a = once.Move({10.5f, 0}, 0, 1.f);
    StrokePath many;
    many.Begin({0, 0});
    std::vector<Vec2> b;
    for (const float x : {0.3f, 0.7f, 1.9f, 2.05f, 3.3f, 5.8f, 5.81f, 7.4f, 9.99f, 10.5f}) {
        for (const Vec2& p : many.Move({x, 0}, 0, 1.f)) b.push_back(p);
    }
    CHECK(a.size() == 10 && b.size() == a.size());
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) CHECK(Near(a[i].x, static_cast<float>(i + 1), 1e-4f) && Near(b[i].x, a[i].x, 1e-4f));
    // 止めている間: 1 秒に kStampsPerSecond 回 (フレームの刻みによらない)。
    auto held = [](float dt, int frames) {
        StrokePath p;
        p.Begin({3, 3});
        size_t n = 0;
        for (int i = 0; i < frames; ++i) n += p.Move({3, 3}, dt, 1.f).size();
        return n;
    };
    CHECK(held(1.f / 32.f, 33) == 10 && held(11.f / 32.f, 3) == 10);
    // 判子の後は時間を数え直す (動かしながらは、時間の判子を足さない)。
    StrokePath moving;
    moving.Begin({0, 0});
    size_t n = 0;
    for (int i = 1; i <= 20; ++i) n += moving.Move({static_cast<float>(i), 0}, 0.05f, 1.f).size();
    CHECK(n == 20);
}

RM_TEST(Terrain_RaiseLowerFlattenAndClamp) {
    const TerrainSize size{1.f, 1, 1, -10.f, 30.f};
    TerrainData t = Flat(size, 0.f);
    BrushSettings b;
    b.radius = 4.f;
    b.strength = 0.5f;
    b.soft = 0.f;
    const float step = 4.f * kRaisePerRadius * 0.5f;  // 1 回の量 = 半径 x 割合 x 強さ
    CHECK(!ApplyStamp(t, BrushTool::Raise, b, false, {10, 10}).empty());
    CHECK(Near(t.Point(10, 10), step, 1e-3f) && Near(t.Point(12, 13), step, 1e-3f) && Near(t.Point(10, 14), 0.f, 1e-3f) && t.Point(10, 14) == t.Point(15, 10) && t.Point(10, 14) == t.Point(40, 40));
    // 下げる = 反対の上げる。
    ApplyStamp(t, BrushTool::Lower, b, false, {10, 10});
    CHECK(Near(t.Point(10, 10), 0.f, 1e-3f));
    ApplyStamp(t, BrushTool::Raise, b, true, {10, 10});
    CHECK(Near(t.Point(10, 10), -step, 1e-3f));
    // 値は 16 ビットに丸めた値 (ファイルと同じ)。
    CHECK(t.Point(10, 10) == Dequantize(Quantize(t.Point(10, 10), size.low, size.high), size.low, size.high));
    // 平ら: 強さ 1 なら決めた高さちょうど。
    b.strength = 1.f;
    b.target = 5.f;
    ApplyStamp(t, BrushTool::Flatten, b, false, {30, 30});
    CHECK(Near(t.Point(30, 30), 5.f, 1e-3f) && Near(t.Point(32, 31), 5.f, 1e-3f) && t.Point(30, 35) == t.Point(40, 40));
    // 半分の強さ: 半分だけ寄る。
    b.strength = 0.5f;
    b.target = 9.f;
    ApplyStamp(t, BrushTool::Flatten, b, false, {30, 30});
    CHECK(Near(t.Point(30, 30), 7.f, 1e-3f));
    // 高さの範囲に切り詰める。
    TerrainData top = Flat(size, 29.99f);
    b.radius = 100.f;
    b.strength = 1.f;
    ApplyStamp(top, BrushTool::Raise, b, false, {32, 32});
    CHECK(Near(top.Point(32, 32), 30.f, 1e-3f));
    // 何も変わらない判子は区画を替えない。
    const auto before = top.chunks[0];
    CHECK(ApplyStamp(top, BrushTool::Raise, b, false, {32, 32}).empty() && top.chunks[0] == before);
    CHECK(ApplyStamp(top, BrushTool::Raise, b, false, {-500, -500}).empty());  // (地形の外)
}

// 弱い筆・小さい筆: 1 回の量が 16 ビットの半目盛りに届かなくても、なぞりの端数 (StampCarry) を持ち越せば効く。持つ値は
// いつも丸めた値のまま。
RM_TEST(Terrain_WeakBrushAddsUpOverAStroke) {
    const TerrainSize size{1.f, 1, 1, -10.f, 30.f};  // 1 目盛り = 40 / 65535 = 約 0.61 mm
    BrushSettings b;
    b.radius = 0.5f;
    b.strength = 0.01f;  // 1 回の量 = 0.5 x 0.05 x 0.01 = 0.25 mm (半目盛り 0.31 mm より小さい)
    b.soft = 0.f;
    TerrainData plain = Flat(size, 0.f);
    const float start = plain.Point(10, 10);
    for (int i = 0; i < 40; ++i) CHECK(ApplyStamp(plain, BrushTool::Raise, b, false, {10, 10}).empty());  // (持ち越さない: 変わらない)
    TerrainData t = Flat(size, 0.f);
    StampCarry carry;
    for (int i = 0; i < 40; ++i) ApplyStamp(t, BrushTool::Raise, b, false, {10, 10}, &carry);
    CHECK(Near(t.Point(10, 10) - start, 40 * 0.00025f, 0.0007f));  // (40 回で 1 cm。ずれは 1 目盛りまで)
    CHECK(t.Point(10, 10) == Dequantize(Quantize(t.Point(10, 10), size.low, size.high), size.low, size.high));
    CHECK(t.Point(12, 10) == start);  // (筆の外)
    // 下げても同じだけ戻る。
    for (int i = 0; i < 40; ++i) ApplyStamp(t, BrushTool::Lower, b, false, {10, 10}, &carry);
    CHECK(Near(t.Point(10, 10), start, 0.0007f));
    // 平ら: 弱くても、決めた高さへ寄り続けて越えない。
    b.strength = 0.002f;
    b.target = 0.05f;
    StampCarry flat;
    for (int i = 0; i < 4000; ++i) ApplyStamp(t, BrushTool::Flatten, b, false, {10, 10}, &flat);
    CHECK(t.Point(10, 10) > start + 0.04f && t.Point(10, 10) <= 0.05f + 0.0007f);
    // 範囲の上の端: 切り詰めた分は持ち越さない (端に着いたあと、下げればすぐ下がる)。
    TerrainData top = Flat(size, 30.f);
    b.radius = 4.f;
    b.strength = 1.f;
    StampCarry edge;
    for (int i = 0; i < 5; ++i) ApplyStamp(top, BrushTool::Raise, b, false, {10, 10}, &edge);
    ApplyStamp(top, BrushTool::Lower, b, false, {10, 10}, &edge);
    CHECK(Near(top.Point(10, 10), 30.f - 4.f * kRaisePerRadius, 1e-3f));
}

RM_TEST(Terrain_SmoothPullsTowardTheAverage) {
    TerrainData t = MakeTerrain({1.f, 1, 1, -10.f, 30.f}, [](int px, int pz) { return px == 10 && pz == 10 ? 9.f : 0.f; });
    BrushSettings b;
    b.radius = 2.f;
    b.strength = 1.f;
    b.soft = 0.f;
    ApplyStamp(t, BrushTool::Smooth, b, false, {10, 10});
    // 真ん中も隣も、判子の前の 3 x 3 の平均 (9 / 9 = 1) に。筆の外は 0 のまま。
    CHECK(Near(t.Point(10, 10), 1.f, 1e-3f) && Near(t.Point(11, 10), 1.f, 1e-3f) && Near(t.Point(11, 11), 1.f, 1e-3f) && t.Point(13, 10) == t.Point(40, 40));
    // 平らな所はならしても変わらない。
    TerrainData flat = Flat({1.f, 1, 1, -10.f, 30.f}, 3.f);
    CHECK(ApplyStamp(flat, BrushTool::Smooth, b, false, {20, 20}).empty());
}

RM_TEST(Terrain_HoleBrushCutsWhereTheWeightIsOverHalf) {
    TerrainData t = Flat({1.f, 1, 1, -10.f, 30.f}, 0.f);
    BrushSettings b;
    b.radius = 3.f;
    b.soft = 100.f;  // w > 0.5 は中心から 1.5 m より近い点: 真ん中・上下左右・斜めの 9 点
    CHECK(!ApplyStamp(t, BrushTool::Hole, b, false, {20, 20}).empty());
    CHECK(HoleCount(t) == 9 && t.Hole(21, 21) && !t.Hole(22, 20));
    CHECK(t.Point(20, 20) == t.Point(40, 40));  // (高さは変えない)
    // Shift: ふさぐ。全部ふさぐと穴の並びは空に戻る。
    ApplyStamp(t, BrushTool::Hole, b, true, {20, 20});
    CHECK(HoleCount(t) == 0 && t.chunks[0]->holes.empty());
}

RM_TEST(Terrain_StampReplacesOnlyTheChunksItChanges) {
    TerrainData t = Flat({1.f, 3, 3, -10.f, 30.f}, 0.f);
    const auto old = t.chunks;
    BrushSettings b;
    b.radius = 3.f;
    b.strength = 1.f;
    const auto swaps = ApplyStamp(t, BrushTool::Raise, b, false, {64.f, 64.f});  // 4 つの区画の角
    CHECK(swaps.size() == 4);
    for (const ChunkSwap& s : swaps) {
        const size_t i = static_cast<size_t>(s.index);
        CHECK(s.before == old[i] && t.chunks[i] != old[i] && t.chunks[i]->version != old[i]->version);
        CHECK(old[i]->heights == Flat({1.f, 3, 3, -10.f, 30.f}, 0.f).chunks[i]->heights);  // (前の写しは書き換えない)
    }
    CHECK(swaps[0].index == 0 && swaps[1].index == 1 && swaps[2].index == 3 && swaps[3].index == 4);
    CHECK(t.chunks[8] == old[8] && t.chunks[2] == old[2]);
    // メッシュの印: 区画 (1, 1) が変わると、まわり 3 x 3 の印が変わる。遠い区画は同じ。
    TerrainData big = Flat({1.f, 4, 4, -10.f, 30.f}, 0.f);
    std::vector<uint64_t> keys;
    for (int i = 0; i < 16; ++i) keys.push_back(ChunkMeshKey(big, i % 4, i / 4));
    auto c = std::make_shared<TerrainChunk>(*big.chunks[5]);
    c->version = NextChunkVersion();
    big.chunks[5] = std::move(c);
    for (int i = 0; i < 16; ++i) {
        const bool near = i % 4 <= 2 && i / 4 <= 2;
        CHECK((ChunkMeshKey(big, i % 4, i / 4) != keys[static_cast<size_t>(i)]) == near);
    }
}

RM_TEST(Terrain_PackedChunksRoundTrip) {
    TerrainData t = Bumpy({1.f, 2, 2, -10.f, 30.f});
    Punch(t, {{70, 3}});
    for (size_t i = 0; i < t.chunks.size(); ++i) {
        const TerrainChunk& c = *t.chunks[i];
        const std::string bytes = PackChunk(c, t.size);
        CHECK(bytes.size() >= c.heights.size() * (c.holes.empty() ? 2 : 3));  // (キー付きのチャンク: 高さ 2 バイト・穴 1 バイト + 見出し)
        const auto back = UnpackChunk(bytes, t.size, c.x, c.z);
        CHECK(back && back->heights == c.heights && back->holes == c.holes && back->version != c.version);
    }
    // 大きさの合わない区画 (端でない区画に 65 x 65 点・外の区画) は戻さない。
    CHECK(!UnpackChunk(PackChunk(*t.chunks[3], t.size), t.size, 0, 0));
    CHECK(!UnpackChunk(PackChunk(*t.chunks[0], t.size), t.size, 5, 0));
}

RM_TEST(Terrain_GrowKeepsTheGroundInPlace) {
    TerrainData t = Bumpy({1.f, 2, 2, -10.f, 30.f});
    Punch(t, {{3, 3}});
    const auto g = GrowTerrain(t, 1, 0, 0, 1);  // 西に 1 列、北に 1 列
    CHECK(g && g->size.chunksX == 3 && g->size.chunksZ == 3 && g->chunks.size() == 9);
    if (!g) return;
    for (int pz : {0, 17, 64, 128}) {
        for (int px : {0, 31, 64, 128}) CHECK(g->Point(px + 64, pz) == t.Point(px, pz));  // (西に足した分ずれる)
    }
    CHECK(g->Hole(67, 3) && !g->Hole(3, 3) && HoleCount(*g) == 1);
    CHECK(g->Point(0, 5) == t.Point(0, 5) && g->Point(70, 190) == t.Point(6, 128));  // 新しい点は一番近い前の端の点
    for (const auto& c : g->chunks) CHECK(c->width == OwnedPoints(c->x, 3) && c->depth == OwnedPoints(c->z, 3));
    const auto e = GrowTerrain(t, 0, 1, 0, 0);  // 東: 点の番号は変わらない
    CHECK(e && e->Point(100, 50) == t.Point(100, 50) && e->Point(150, 50) == t.Point(128, 50));
    CHECK(!GrowTerrain(t, 127, 0, 0, 0) && !GrowTerrain(t, -1, 0, 0, 0));  // 1 辺 8192 マスを超える
}

RM_TEST(Terrain_ChangeHeightRangeKeepsMetersAndClamps) {
    const TerrainData t = MakeTerrain({1.f, 1, 1, -10.f, 30.f}, [](int px, int) { return static_cast<float>(px % 20) - 5.f; });  // -5 〜 14 m
    const auto r = ChangeHeightRange(t, 0.f, 10.f);
    CHECK(r && r->size.low == 0.f && r->size.high == 10.f);
    if (!r) return;
    CHECK(Near(r->Point(10, 0), 5.f, 1e-3f) && r->Point(0, 0) == 0.f && Near(r->Point(19, 0), 10.f, 1e-3f));
    CHECK(!ChangeHeightRange(t, 5.f, 5.f) && !ChangeHeightRange(t, NAN, 5.f));
}

RM_TEST(TerrainStore_ReusesUnchangedChunksAndReloadsOutsideChanges) {
    using namespace rm::game_x_terrain;
    TerrainStore store;
    const AssetRef ref{"0123456789abcdef0123456789abcd01"};
    std::string content = WriteTerrainFile(EncodeTerrain(Bumpy({1.f, 2, 2, -10.f, 30.f})));
    const TerrainStore::Reader read = [&](const AssetRef& r) -> std::optional<std::string> {
        if (r == ref) return content;
        return std::nullopt;
    };
    StoredTerrain* s = store.Get(ref, read, nullptr, 0.0, true);
    CHECK(s && s->editable && s->data.chunks.size() == 4);
    if (!s) return;
    const uint64_t generation = s->generation;
    CHECK(TerrainStore::Write(*s) == content);  // 変わっていなければ同じバイト列 (区画の base64 を使い回す)
    // 筆で区画 0 だけ変える: 書いた物は区画 0 だけ違う。
    BrushSettings b;
    b.radius = 4.f;
    b.strength = 1.f;
    CHECK(ApplyStamp(s->data, BrushTool::Raise, b, false, {10, 10}).size() == 1);
    const std::string written = TerrainStore::Write(*s);
    std::string err;
    const auto a = ReadTerrainFile(content, &err), w = ReadTerrainFile(written, &err);
    CHECK(a && w && a->chunks[0].heights != w->chunks[0].heights && a->chunks[1].heights == w->chunks[1].heights && a->chunks[3].heights == w->chunks[3].heights);
    const auto decoded = ReadTerrain(written, &err);
    CHECK(decoded && SameHeights(*decoded, s->data));
    // 自分の書いた物は読み直さない。
    content = written;
    CHECK(store.Get(ref, read, nullptr, 1.0, true) == s && s->generation == generation);
    // 外で変わった: 0.25 秒ごとに見て、印が違えば読み直す (区画の数も変わる)。
    content = WriteTerrainFile(EncodeTerrain(Bumpy({1.f, 3, 2, -10.f, 30.f})));
    store.Get(ref, read, nullptr, 1.1, true);
    CHECK(s->generation == generation && s->data.size.chunksX == 2);
    store.Get(ref, read, nullptr, 1.1, true, true);  // (force: 今すぐ)
    CHECK(s->generation != generation && s->data.size.chunksX == 3 && s->data.chunks.size() == 6);
    // ゲーム (recheck なし) は 1 回読むだけ。焼いた形も読める (書かない)。
    TerrainStore game;
    std::string baked = WriteBakedTerrain(Bumpy({1.f, 1, 1, -10.f, 30.f}));
    const TerrainStore::Reader bakedRead = [&](const AssetRef&) -> std::optional<std::string> { return baked; };
    StoredTerrain* g = game.Get(ref, bakedRead, nullptr, 0.0, false);
    CHECK(g && !g->editable && g->data.chunks.size() == 1);
    baked = "broken";
    CHECK(game.Get(ref, bakedRead, nullptr, 5.0, false) == g);
    // 見つからない・読めない: null。10 秒使わない地形は捨てる。
    CHECK(!store.Get(AssetRef{"0123456789abcdef0123456789abcd02"}, read, nullptr, 2.0, true) && store.Count() == 2);
    store.Get(ref, read, nullptr, 20.0, true);
    CHECK(store.Count() == 1);
    CHECK(ContentHash("abc") != ContentHash("abd") && ContentHash("abcdefgh12") != ContentHash("abcdefgh13") && ContentHash("") == ContentHash(""));
}

RM_TEST(TerrainStore_KeepsUnknownKeysAndAdopts) {
    using namespace rm::game_x_terrain;
    auto doc = json::Parse(WriteTerrainFile(EncodeTerrain(Bumpy({1.f, 1, 1, -10.f, 30.f}))));
    CHECK(doc.has_value());
    if (!doc) return;
    doc->Set("future", 7);
    json::Value chunk = doc->Get("chunks").Items()[0];
    chunk.Set("moss", "x");
    json::Value chunks = json::Value::MakeArray();
    chunks.Push(chunk);
    doc->Set("chunks", chunks);
    const std::string content = json::Write(*doc);
    TerrainStore store;
    const AssetRef ref{"0123456789abcdef0123456789abcd03"};
    StoredTerrain* s = store.Get(ref, [&](const AssetRef&) -> std::optional<std::string> { return content; }, nullptr, 0.0, true);
    CHECK(s != nullptr);
    if (!s) return;
    BrushSettings b;
    b.strength = 1.f;
    ApplyStamp(s->data, BrushTool::Hole, b, false, {30, 30});
    const std::string written = TerrainStore::Write(*s);
    CHECK(written.find("\"future\"") != std::string::npos && written.find("\"moss\"") != std::string::npos && written.find("1*") != std::string::npos);
    // Adopt: 中身ごと替える (区画を足す・高さの範囲の Undo)。
    const uint64_t generation = s->generation;
    const auto grown = GrowTerrain(s->data, 0, 1, 0, 0);
    std::string err;
    CHECK(grown && store.Adopt(ref, WriteTerrainFile(EncodeTerrain(*grown)), &err));
    CHECK(s->generation != generation && s->data.size.chunksX == 2 && HoleCount(s->data) > 0);
    CHECK(!store.Adopt(ref, "{broken", &err) && store.Get(ref, nullptr, nullptr, 0.0, false) == nullptr);
}
