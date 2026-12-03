// 地形 (plugins/rm_engine/terrain、docs/TERRAIN.md 5): .rmterrain の往復 (バイト一致・知らないキー)・壊れたファイル
// (base64・区画の数と大きさ・新しい版)・区画が点を 1 つずつ持つこと (端の区画)・HeightAt / NormalAt と区画のメッシュの
// 三角形が同じこと・見本の起伏・焼いた形の往復 (知らないチャンクを飛ばす)。

#include "Test.h"

#include "base/Base64.h"
#include "base/Json.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <cmath>
#include <cstring>
#include <functional>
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
        CHECK(SizeProblem({1.f, 32, 32, -100.f, 400.f}) == std::nullopt);
        CHECK(SizeProblem({1.f, 33, 1, -100.f, 400.f}).has_value());  // 1 辺 2048 マスを超える
        CHECK(SizeProblem({0.05f, 1, 1, -100.f, 400.f}).has_value());
        CHECK(SizeProblem({9.f, 1, 1, -100.f, 400.f}).has_value());
        CHECK(SizeProblem({1.f, 1, 1, 10.f, 10.f}).has_value());
    }
    // 地形のファイルでない・新しい版・JSON でない。
    CHECK(!ReadTerrainFile(R"({"kind": "rm_engine.material"})", &err));
    CHECK(!ReadTerrainFile(R"({"kind": "rm_engine.terrain", "format": 2})", &err) && err.find("新しい版") != std::string::npos);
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
    // 知らないチャンク (後の版の SPLT など) は飛ばす。
    std::string more = baked;
    const char unknown[] = {'S', 'P', 'L', 'T', 3, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3};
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
}

RM_TEST(Terrain_QuantizeClampsToTheRange) {
    CHECK(Quantize(-1000.f, -100.f, 400.f) == 0 && Quantize(1000.f, -100.f, 400.f) == 65535);
    CHECK(Near(Dequantize(Quantize(12.345f, -100.f, 400.f), -100.f, 400.f), 12.345f, 0.004f));
    CHECK(Quantize(NAN, -100.f, 400.f) == 0);
}
