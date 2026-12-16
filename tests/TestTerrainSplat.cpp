// 地形の段階 4 (塗り分け。docs/TERRAIN.md 5 の Splat・5-1 の「塗る」・5-4・7 の SPLT): 重みの足し算 (合計 255・割合のまま減らす・
// 端数)・区画の層 (持たせる・決まった形に)・「塗る」の筆 (選んだ層が濃くなる・薄くする・触った区画だけ)・.rmterrain と焼いた形
// (SPLT) と Undo の詰めたバイト列の往復・壊れた重み・GPU の形 (RGBA 2 枚・区画の四角)・マスの一番濃い層・(x, z) の重み・
// 層を足す / 消す・区画を足しても重みがそのまま・塗り分けのシェーダーがコンパイルできる (描くときと同じやり方)。

#include "Test.h"

#include "base/Base64.h"
#include "base/Json.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"
#include "rm_engine/terrain/runtime/TerrainMaps.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdint>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#pragma comment(lib, "d3dcompiler.lib")

using namespace rm;
using namespace rm::terrain;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

int Sum(std::span<const uint8_t> w) { return std::accumulate(w.begin(), w.end(), 0); }

// 3 層 (土 1・草地 2・岩 3) のゆるい起伏の地形。
TerrainData ThreeLayers(const TerrainSize& size) {
    TerrainData t = NewTerrain(size, "土");
    CHECK(AddLayer(t, "草地") == 2 && AddLayer(t, "岩") == 3);
    return t;
}

BrushSettings PaintBrush(int layer, float radius, float strength = 1.f) {
    BrushSettings b;
    b.radius = radius;
    b.strength = strength;
    b.soft = 0.f;  // (くっきり: 半径の中は全部 w = 1)
    b.layer = layer;
    return b;
}

bool SameWeights(const TerrainData& a, const TerrainData& b) {
    if (a.chunks.size() != b.chunks.size()) return false;
    for (size_t i = 0; i < a.chunks.size(); ++i) {
        if (a.chunks[i]->layers != b.chunks[i]->layers || a.chunks[i]->weights != b.chunks[i]->weights) return false;
    }
    return true;
}

bool AllSumsAre255(const TerrainData& t) {
    for (const auto& c : t.chunks) {
        const size_t n = c->layers.size();
        if (n == 0) continue;
        if (c->weights.size() != c->heights.size() * n) return false;
        for (size_t p = 0; p < c->heights.size(); ++p) {
            if (Sum(std::span<const uint8_t>(c->weights.data() + p * n, n)) != kFullWeight) return false;
        }
    }
    return true;
}

bool Compiles(const std::string& hlsl, const char* entry, const char* target, std::string* error = nullptr) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
    const HRESULT hr = D3DCompile(hlsl.data(), hlsl.size(), "terrain", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && error && errors) *error = static_cast<const char*>(errors->GetBufferPointer());
    return SUCCEEDED(hr);
}

}  // namespace

// 足し算: 選んだ層を増やし、ほかを今の割合で減らす。合計はいつも 255。負の量は減らしてほかへ (ほかが 0 なら fallback へ)。
RM_TEST(TerrainSplat_AddWeightKeepsTheSumAt255) {
    std::vector<uint8_t> w{255, 0, 0};
    CHECK(AddWeight(w, 1, 0.4f) && w[1] == 102 && w[0] == 153 && w[2] == 0);
    CHECK(AddWeight(w, 2, 0.2f) && w[2] == 51 && Sum(w) == 255);
    // ほかは割合のまま (153 : 102 = 3 : 2 -> 残り 204 を 3 : 2 に)。
    CHECK(w[0] == 122 && w[1] == 82);
    // いっぱい: もう変わらない。
    std::vector<uint8_t> full{0, 255};
    CHECK(!AddWeight(full, 1, 0.5f) && full[1] == 255);
    CHECK(AddWeight(full, 1, 2.f) == false);  // (量は -1..1 に)
    // 減らす: ほかの割合で。ほかが全部 0: fallback (既定は 0 番。k = 0 なら 1 番)。
    std::vector<uint8_t> one{0, 255, 0};
    CHECK(AddWeight(one, 1, -0.2f) && one[1] == 204 && one[0] == 51 && one[2] == 0);
    std::vector<uint8_t> two{0, 255, 0};
    CHECK(AddWeight(two, 1, -0.2f, 2) && two[2] == 51 && two[0] == 0);
    std::vector<uint8_t> first{255, 0};
    CHECK(AddWeight(first, 0, -1.f) && first[0] == 0 && first[1] == 255);
    // 層が 1 つ: 減らせない。小さすぎる量 (丸めて 0)・NaN: 変わらない。
    std::vector<uint8_t> alone{255};
    CHECK(!AddWeight(alone, 0, -0.5f) && alone[0] == 255);
    std::vector<uint8_t> same{100, 155};
    CHECK(!AddWeight(same, 0, 0.001f) && !AddWeight(same, 0, NAN) && !AddWeight(same, 5, 0.5f));
    // たくさん試しても合計は 255・0..255 (端数の配り方)。
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> amount(-1.f, 1.f);
    std::vector<uint8_t> r{60, 70, 80, 45, 0, 0, 0, 0};
    for (int i = 0; i < 5000; ++i) {
        AddWeight(r, static_cast<size_t>(i % 8), amount(rng));
        if (Sum(r) != 255) {
            CHECK(false);
            break;
        }
    }
    // そろえる: 割合のまま 255 に。全部 0: 0 番。
    std::vector<uint8_t> half{50, 50, 0};
    NormalizeWeights(half);
    CHECK(Sum(half) == 255 && (half[0] == 128 || half[0] == 127) && half[2] == 0);
    std::vector<uint8_t> zero{0, 0, 0};
    NormalizeWeights(zero);
    CHECK(zero[0] == 255 && zero[1] == 0);
}

// 区画の層: 塗っていない区画に層を持たせると 1 つ目の層が 255 で始まる。決まった形: 0 の層を外し、1 つ目の層だけなら塗って
// いない区画に戻す。
RM_TEST(TerrainSplat_ChunkLayersEnsureAndTidy) {
    TerrainData t = ThreeLayers({1.f, 1, 1, -10.f, 30.f});
    TerrainChunk c = *t.chunks[0];
    CHECK(c.layers.empty());
    CHECK(EnsureChunkLayer(c, 3, 1) == 1 && c.layers == std::vector<int>({1, 3}) && c.weights.size() == c.heights.size() * 2);
    CHECK(c.weights[0] == 255 && c.weights[1] == 0 && EnsureChunkLayer(c, 3, 1) == 1 && ChunkLayerSlot(c, 2) == -1);
    TidyWeights(c, 1);  // (岩はどこも 0: 外す -> 土だけ 255: 塗っていない)
    CHECK(c.layers.empty() && c.weights.empty());
    EnsureChunkLayer(c, 2, 1);
    c.weights[1] = 255;  // (点 0: 草地だけ。合計が 510: そろえる)
    TidyWeights(c, 1);
    CHECK(c.layers == std::vector<int>({1, 2}) && c.weights[0] == 128 && c.weights[1] == 127);  // (510 を 255 に: 端数は前の層へ)
    // 重みの数が合わない: 塗っていない区画にする。
    TerrainChunk broken = *t.chunks[0];
    broken.layers = {1, 2};
    broken.weights = {1, 2, 3};
    TidyWeights(broken, 1);
    CHECK(broken.layers.empty() && broken.weights.empty());
}

// 「塗る」の筆: 半径の中の点で選んだ層が濃くなり、合計は 255。触った区画だけ新しい写し。Shift (反対) で薄くなり、ほかに層が
// 無い点は 1 つ目の層へ。無い層は塗らない。
RM_TEST(TerrainSplat_PaintBrushRaisesTheChosenLayer) {
    TerrainData t = ThreeLayers({1.f, 2, 2, -10.f, 30.f});
    const auto before = t.chunks;
    const auto swaps = ApplyStamp(t, BrushTool::Paint, PaintBrush(2, 5.f, 0.5f), false, {20.f, 20.f});
    CHECK(swaps.size() == 1 && swaps[0].index == 0 && swaps[0].before == before[0] && t.chunks[1] == before[1]);
    PointWeights w = WeightsAt(t, 20, 20);
    CHECK(w[1] == 128 && w[0] == 127 && w[2] == 0);  // (0.5 x 255 = 127.5 -> 128)
    CHECK(WeightsAt(t, 26, 20)[0] == 255);           // (半径の外)
    ApplyStamp(t, BrushTool::Paint, PaintBrush(2, 5.f, 0.5f), false, {20.f, 20.f});
    CHECK(WeightsAt(t, 20, 20)[1] == 255 && AllSumsAre255(t));
    // 区画の境目をまたぐ: 両方の区画 (端の点は持ち主へ)。
    const auto across = ApplyStamp(t, BrushTool::Paint, PaintBrush(3, 3.f, 1.f), false, {64.f, 30.f});
    CHECK(across.size() == 2 && WeightsAt(t, 64, 30)[2] == 255 && WeightsAt(t, 63, 30)[2] == 255 && WeightsAt(t, 65, 30)[2] == 255);
    // 反対: 薄くする。ほかが無い点 (草地だけ) は 1 つ目の層 (土) へ。
    ApplyStamp(t, BrushTool::Paint, PaintBrush(2, 2.f, 0.2f), true, {20.f, 20.f});
    w = WeightsAt(t, 20, 20);
    CHECK(w[1] == 204 && w[0] == 51 && AllSumsAre255(t));
    // 1 つ目の層を塗っていない区画で薄くする: 何も変わらない。無い層: 塗らない。
    CHECK(ApplyStamp(t, BrushTool::Paint, PaintBrush(1, 3.f), true, {100.f, 100.f}).empty());
    CHECK(ApplyStamp(t, BrushTool::Paint, PaintBrush(9, 3.f), false, {100.f, 100.f}).empty());
    // 塗った所を全部 土 に戻すと、区画は塗っていない形に戻る。
    TerrainData u = ThreeLayers({1.f, 1, 1, -10.f, 30.f});
    ApplyStamp(u, BrushTool::Paint, PaintBrush(3, 4.f), false, {30.f, 30.f});
    CHECK(!u.chunks[0]->layers.empty());
    ApplyStamp(u, BrushTool::Paint, PaintBrush(1, 6.f), false, {30.f, 30.f});
    CHECK(u.chunks[0]->layers.empty() && u.chunks[0]->weights.empty());
}

// とても弱い「塗る」: 1 回の量が重みの半目盛り (0.5 / 255) に届かなくても、なぞりの端数を持ち越せば塗れる。
RM_TEST(TerrainSplat_WeakPaintAddsUpOverAStroke) {
    TerrainData t = ThreeLayers({1.f, 1, 1, -10.f, 30.f});
    const BrushSettings weak = PaintBrush(2, 3.f, 0.001f);
    for (int i = 0; i < 100; ++i) ApplyStamp(t, BrushTool::Paint, weak, false, {20.f, 20.f});
    CHECK(t.chunks[0]->layers.empty());  // (持ち越さない: 何度押しても変わらない)
    StampCarry carry;
    for (int i = 0; i < 100; ++i) ApplyStamp(t, BrushTool::Paint, weak, false, {20.f, 20.f}, &carry);
    const int painted = WeightsAt(t, 20, 20)[1];
    CHECK(painted >= 24 && painted <= 27 && AllSumsAre255(t));  // (100 x 0.001 x 255 = 25.5)
}

// .rmterrain (layers + weights の base64)・焼いた形 (SPLT)・Undo の詰めたバイト列の往復。塗っていない区画は何も持たない。
// 壊れた重み (base64 でない・数が合わない・同じ層が 2 つ) は読まない。
RM_TEST(TerrainSplat_FileBakeAndPackedRoundTrip) {
    TerrainData t = ThreeLayers({1.f, 2, 2, -10.f, 30.f});
    t.layers[2].area = "岩場";
    ApplyStamp(t, BrushTool::Paint, PaintBrush(2, 10.f, 0.7f), false, {30.f, 30.f});
    ApplyStamp(t, BrushTool::Paint, PaintBrush(3, 6.f, 0.4f), false, {35.f, 30.f});
    const std::string text = WriteTerrainFile(EncodeTerrain(t));
    std::string err;
    const auto file = ReadTerrainFile(text, &err);
    CHECK(file && file->chunks[0].layers == std::vector<int>({1, 2, 3}) && !file->chunks[0].weights.empty() && file->chunks[3].layers.empty() &&
          file->chunks[3].weights.empty() && file->layers[2].area == "岩場");
    const auto back = ReadTerrain(text, &err);
    CHECK(back && SameWeights(*back, t) && back->layers[2].area == "岩場");
    CHECK(back && WriteTerrainFile(EncodeTerrain(*back)) == text);
    // 焼いた形: SPLT とエリアの名前。
    const std::string baked = WriteBakedTerrain(t);
    const auto bakedBack = ReadBakedTerrain(baked, &err);
    CHECK(bakedBack && SameWeights(*bakedBack, t) && bakedBack->layers.size() == 3 && bakedBack->layers[2].area == "岩場");
    // Undo の詰めたバイト列: 塗った区画も、塗っていない区画も。
    for (const auto& c : t.chunks) {
        const auto unpacked = UnpackChunk(PackChunk(*c, t.size), t.size, c->x, c->z);
        CHECK(unpacked && unpacked->layers == c->layers && unpacked->weights == c->weights && unpacked->heights == c->heights);
    }
    // 壊れた重み。
    if (!file) return;
    TerrainFile f = *file;
    f.chunks[0].weights = "***";
    CHECK(!DecodeTerrain(f, &err) && err.find("重み") != std::string::npos);
    f = *file;
    f.chunks[0].layers = {1, 2};  // (3 層分の重みに 2 層)
    CHECK(!DecodeTerrain(f, &err));
    f = *file;
    f.chunks[0].layers = {1, 2, 2};
    CHECK(!DecodeTerrain(f, &err) && err.find("2 つ") != std::string::npos);
    // 前の版のファイル (layers / weights のキーが無い): 塗っていない区画。
    auto doc = json::Parse(WriteTerrainFile(EncodeTerrain(ThreeLayers({1.f, 1, 1, -10.f, 30.f}))));
    CHECK(doc.has_value());
    if (!doc) return;
    json::Value chunk = doc->Get("chunks").Items()[0];
    json::Value old = json::Value::MakeObject();
    for (const char* key : {"x", "z", "heights"}) old.Set(key, chunk.Get(key));
    json::Value chunks = json::Value::MakeArray();
    chunks.Push(old);
    doc->Set("chunks", chunks);
    const auto older = ReadTerrain(json::Write(*doc), &err);
    CHECK(older && older->chunks[0]->layers.empty() && WeightsAt(*older, 3, 3)[0] == 255);
}

// GPU の形: 層の場所 k は (k / 4) 枚目の (k % 4) 番目のチャンネル。区画の四角は地形全体の絵の同じ所と同じ。知らない層の番号は
// 1 つ目の層として読む。
RM_TEST(TerrainSplat_GpuFormPacksChunkRectangles) {
    TerrainData t = ThreeLayers({1.f, 3, 2, -10.f, 30.f});
    CHECK(AddLayer(t, "4") && AddLayer(t, "5") && AddLayer(t, "6"));  // (6 層: 2 枚目も使う)
    ApplyStamp(t, BrushTool::Paint, PaintBrush(6, 8.f, 0.6f), false, {70.f, 70.f});
    ApplyStamp(t, BrushTool::Paint, PaintBrush(2, 8.f, 0.3f), false, {75.f, 70.f});
    std::vector<uint8_t> first, second, holes;
    std::vector<uint16_t> heights;
    const MapLayout l = LayoutOf(t);  // (2048 マスまで: 粗い絵 = 全部の点)
    PackCoarse(t, l, {0, 0, l.coarseX, l.coarseZ}, false, heights, holes, first, second);
    const size_t width = static_cast<size_t>(t.PointsX());
    CHECK(first.size() == width * static_cast<size_t>(t.PointsZ()) * 4 && second.size() == first.size());
    const PointWeights w = WeightsAt(t, 70, 70);
    const size_t at = (70 * width + 70) * 4;
    CHECK(first[at] == w[0] && first[at + 1] == w[1] && second[at + 1] == w[5] && w[5] > 0 && w[1] > 0 && first[at] + first[at + 1] + second[at + 1] == 255);
    bool same = true;
    for (int i = 0; i < static_cast<int>(t.chunks.size()); ++i) {
        const PointRect r = ChunkPointRect(t, i);
        std::vector<uint8_t> a, b, o;
        std::vector<uint16_t> h;
        PackCoarse(t, l, CoarseRectOf(t, l, i), false, h, o, a, b);
        same = same && a.size() == static_cast<size_t>(r.width * r.depth * 4);
        for (int j = 0; j < r.depth && same; ++j) {
            for (int k = 0; k < r.width * 4; ++k) {
                const size_t full = (static_cast<size_t>(r.z + j) * width + static_cast<size_t>(r.x)) * 4 + static_cast<size_t>(k);
                same = same && a[static_cast<size_t>(j * r.width * 4 + k)] == first[full] && b[static_cast<size_t>(j * r.width * 4 + k)] == second[full];
            }
        }
    }
    CHECK(same);
    // 端の区画は 1 列多い。
    CHECK(ChunkPointRect(t, 2).width == 65 && ChunkPointRect(t, 0).width == 64 && ChunkPointRect(t, 5).depth == 65 && ChunkPointRect(t, 4).x == 64);
    // 知らない番号 (ファイルを手で書いた): 1 つ目の層。
    auto c = std::make_shared<TerrainChunk>(*t.chunks[0]);
    c->layers = {42};
    c->weights.assign(c->heights.size(), 255);
    t.chunks[0] = c;
    CHECK(WeightsAt(t, 3, 3)[0] == 255);
}

// マスの一番濃い層 (4 隅の和。同じなら場所の小さい方) と (x, z) の重み (4 点から線形に。合計 1)。
RM_TEST(TerrainSplat_DominantLayerAndWeightsAt) {
    TerrainData t = ThreeLayers({1.f, 1, 1, -10.f, 30.f});
    CHECK(DominantLayer(t, 10, 10) == 0);
    ApplyStamp(t, BrushTool::Paint, PaintBrush(3, 3.5f), false, {20.f, 20.f});
    CHECK(DominantLayer(t, 19, 19) == 2 && DominantLayer(t, 10, 10) == 0 && WeightsAt(t, 20, 20)[2] == 255 && WeightsAt(t, 24, 20)[2] == 0);
    // 点の上: その点の重み。点と点の間: 線形。
    const auto on = LayerWeightsAt(t, 20.f, 20.f);
    CHECK(on && Near((*on)[2], 1.f) && Near((*on)[0], 0.f));
    const auto mid = LayerWeightsAt(t, 23.5f, 20.f);  // (点 23 は岩、24 は土)
    CHECK(mid && Near((*mid)[2], 0.5f) && Near((*mid)[0], 0.5f) && Near((*mid)[0] + (*mid)[1] + (*mid)[2], 1.f));
    CHECK(!LayerWeightsAt(t, -1.f, 3.f) && !LayerWeightsAt(t, 3.f, 65.f) && !LayerWeightsAt(t, NAN, 3.f));
    // 同じ: 場所の小さい方 (4 隅のうち 2 つが岩・2 つが土)。
    CHECK(DominantLayer(t, 23, 18) == 0);
}

// 層を足す (8 つまで) / 消す (重みはほかの層へ・1 つは残す・1 つ目を消すと次が 1 つ目)。区画を足しても重みはそのまま。
RM_TEST(TerrainSplat_AddRemoveLayersAndGrow) {
    TerrainData t = ThreeLayers({1.f, 2, 1, -10.f, 30.f});
    ApplyStamp(t, BrushTool::Paint, PaintBrush(2, 6.f, 0.6f), false, {20.f, 20.f});
    ApplyStamp(t, BrushTool::Paint, PaintBrush(3, 6.f, 0.5f), false, {20.f, 20.f});
    const PointWeights w0 = WeightsAt(t, 20, 20);
    CHECK(w0[0] > 0 && w0[1] > 0 && w0[2] > 0);
    // 区画を足す (西と北に 1 列): 同じ場所の点は同じ重み。
    const auto grown = GrowTerrain(t, 1, 0, 0, 1);
    CHECK(grown && WeightsAt(*grown, 20 + 64, 20) == w0 && WeightsAt(*grown, 3, 3)[0] == 255 && AllSumsAre255(*grown));
    // 草地を消す: その分は土と岩へ (割合のまま)。草地の番号を持つ区画は無くなる。
    TerrainData r = t;
    const auto untouched = r.chunks[1];
    CHECK(RemoveLayer(r, 2) && r.layers.size() == 2 && r.LayerIndex(2) == -1 && r.chunks[1] == untouched);
    const PointWeights w1 = WeightsAt(r, 20, 20);
    CHECK(w1[0] + w1[1] == 255 && w1[0] > w0[0] && w1[1] > w0[2] && AllSumsAre255(r));
    for (const auto& c : r.chunks) CHECK(ChunkLayerSlot(*c, 2) < 0);
    // 1 つ目 (土) を消す: 土だけの点は新しい 1 つ目 (岩) になる。
    CHECK(RemoveLayer(r, 1) && r.layers.size() == 1 && r.FirstLayerId() == 3 && WeightsAt(r, 20, 20)[0] == 255 && WeightsAt(r, 3, 3)[0] == 255);
    CHECK(!RemoveLayer(r, 3) && !RemoveLayer(r, 77));  // (最後の 1 つ・無い番号)
    // 8 つまで。番号は今の一番大きい物 + 1。
    TerrainData full = ThreeLayers({1.f, 1, 1, -10.f, 30.f});
    for (int i = 0; i < 5; ++i) CHECK(AddLayer(full, "x").has_value());
    CHECK(full.layers.size() == 8 && !AddLayer(full, "y") && full.layers.back().id == 8);
}

// 塗り分けのシェーダー (TerrainPS) が、描くときと同じやり方 (厳しさを付けた D3DCompile、ps_4_0) でコンパイルできる。
// プラグインの手 (天候の濡れのような Surface) が入っても。ほかのシェーダーも今までどおり。
RM_TEST(TerrainSplat_ShaderCompiles) {
    std::string error;
    const std::string plain = space3d::RendererShaderText();
    CHECK(Compiles(plain, "TerrainPS", "ps_4_0", &error));
    CHECK(Compiles(plain, "MeshPS", "ps_4_0", &error));
    const std::string wet = space3d::RendererShaderText(R"(
void Surface(inout float3 albedo, inout float rough, float metal, float3 wpos, float3 n, float3 ppos, float3 pn) {
    float wet = saturate(surfaceData[0].x) * saturate(n.y);
    albedo *= lerp(1, 0.5, wet);
    rough = lerp(rough, 0.1, wet);
}
)");
    CHECK(Compiles(wet, "TerrainPS", "ps_4_0", &error));
    CHECK(Compiles(wet, "PatchPS", "ps_4_0", &error));
    if (!error.empty()) std::printf("%s\n", error.c_str());
}
