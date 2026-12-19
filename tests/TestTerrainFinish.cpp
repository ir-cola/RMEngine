// 地形の仕上げ (docs/TERRAIN.md 段階 9): 崖で伸ばさない層 (triplanar) の保存と焼いた形・高さの絵 (RAW・向き・往復・大きさ)・
// 草の揺れ・遠い木の絵 (撮る向きと選ぶ四角・GPU で撮って板で描く)。段階 10: CDLOD の地形を GPU で描く (高さの絵・穴・書き直し)。

#include "Test.h"

#include "platform/Image.h"
#include "rm_engine/terrain/runtime/Cdlod.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/Impostor.h"
#include "rm_engine/space3d/runtime/PostMath.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Heightmap.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"
#include "rm_engine/terrain/runtime/TerrainMaps.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <thread>
#include <cmath>
#include <numbers>
#include <string>

using namespace rm;
using namespace rm::terrain;

namespace {

bool Close(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

TerrainSize OneChunk() {
    TerrainSize size;
    size.cell = 1.f;
    size.chunksX = size.chunksZ = 1;
    size.low = -10.f, size.high = 100.f;
    return size;
}

// 1 区画の地形: 高さ = px * 0.5 + pz (向きが分かるように、西 → 東と南 → 北で違う坂)。
TerrainData Slope() {
    TerrainData t = NewTerrain(OneChunk(), "土");
    auto c = std::make_shared<TerrainChunk>(*t.chunks[0]);
    for (int j = 0; j < c->depth; ++j) {
        for (int i = 0; i < c->width; ++i) {
            c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(static_cast<float>(i) * 0.5f + static_cast<float>(j), -10.f, 100.f), -10.f, 100.f);
        }
    }
    c->version = NextChunkVersion();
    t.chunks[0] = std::move(c);
    return t;
}

}  // namespace

RM_TEST(TerrainFinish_TriplanarSurvivesFileAndBake) {
    TerrainData t = NewTerrain(OneChunk(), "土");
    t.layers[0].triplanar = true;
    std::string err;
    const auto file = ReadTerrainFile(WriteTerrainFile(EncodeTerrain(t)), &err);
    CHECK(file && file->layers.size() == 1 && file->layers[0].triplanar);
    const auto baked = ReadBakedTerrain(WriteBakedTerrain(t), &err);
    CHECK(baked && baked->layers.size() == 1 && baked->layers[0].triplanar);
    // 既定はオフ (前の版のファイルもオフのまま)。
    const TerrainData plain = NewTerrain(OneChunk(), "土");
    const auto again = ReadBakedTerrain(WriteBakedTerrain(plain), &err);
    CHECK(again && !again->layers[0].triplanar);
}

RM_TEST(TerrainFinish_ReadRaw16IsLittleEndianSquare) {
    // 2 x 2: 0x0102, 0xffff, 0, 0x8000
    const std::string bytes{"\x02\x01\xff\xff\x00\x00\x00\x80", 8};
    std::string err;
    const auto img = ReadRaw16(bytes, &err);
    CHECK(img && img->width == 2 && img->height == 2);
    CHECK(img->pixels[0] == 0x0102 && img->pixels[1] == 0xffff && img->pixels[2] == 0 && img->pixels[3] == 0x8000);
    CHECK(!ReadRaw16(std::string(6, '\0'), &err) && !err.empty());  // 3 画素: 正方形ではない
    CHECK(!ReadRaw16(std::string(9, '\0'), &err));                  // 奇数のバイト
}

RM_TEST(TerrainFinish_HeightImageTopRowIsNorth) {
    // 2 x 2 の絵: 上の行 (北 = +Z) が白、下の行 (南) が黒。
    HeightImage img;
    img.width = img.height = 2;
    img.pixels = {65535, 65535, 0, 0};
    const TerrainData t = ApplyHeightImage(NewTerrain(OneChunk(), "土"), img, 0.f, 50.f);
    const float step = (100.f - -10.f) / 65535.f;
    CHECK(Close(t.Point(0, 0), 0.f, step) && Close(t.Point(64, 0), 0.f, step));     // 南の端
    CHECK(Close(t.Point(0, 64), 50.f, step) && Close(t.Point(64, 64), 50.f, step));  // 北の端
    CHECK(Close(t.Point(10, 32), 25.f, 0.01f));                                      // 真ん中は双線形で半分
}

RM_TEST(TerrainFinish_HeightImageRoundTrip) {
    const TerrainData t = Slope();
    const HeightImage img = HeightImageOf(t, -10.f, 100.f);
    CHECK(img.width == t.PointsX() && img.height == t.PointsZ());
    // 絵の左上 = 西の北の端 (px 0, pz 64)、右下 = 東の南の端。
    CHECK(img.pixels[0] == static_cast<uint16_t>(std::lround((t.Point(0, 64) + 10.f) / 110.f * 65535.f)));
    CHECK(img.pixels.back() == static_cast<uint16_t>(std::lround((t.Point(64, 0) + 10.f) / 110.f * 65535.f)));
    const TerrainData back = ApplyHeightImage(NewTerrain(OneChunk(), "土"), img, -10.f, 100.f);
    bool same = true;
    for (int pz = 0; pz < t.PointsZ(); ++pz) {
        for (int px = 0; px < t.PointsX(); ++px) same = same && Close(back.Point(px, pz), t.Point(px, pz), 0.01f);
    }
    CHECK(same);
    // 区画は新しい版 (描く側が作り直す)。
    CHECK(back.chunks[0]->version != t.chunks[0]->version);
}

// 16 ビットの灰色の PNG (高さの絵の書き出しと取り込み): 書いて読むと同じ値 (8 ビットに落ちない)。
RM_TEST(TerrainFinish_Gray16PngRoundTrip) {
    platform::Gray16 image;
    image.width = 3, image.height = 2;
    image.pixels = {0, 1, 257, 32768, 65534, 65535};
    std::string err;
    const auto png = platform::EncodeGray16Png(platform::ThreadImagingFactory(), image, &err);
    CHECK(png && png->size() > 8 && png->substr(1, 3) == "PNG");
    if (!png) return;
    const auto back = platform::DecodeGray16(platform::ThreadImagingFactory(), std::span(reinterpret_cast<const uint8_t*>(png->data()), png->size()), &err);
    CHECK(back && back->width == 3 && back->height == 2 && back->pixels == image.pixels);
    // 絵でない物は読めない (わけが入る)。
    const std::string junk = "not an image";
    CHECK(!platform::DecodeGray16(platform::ThreadImagingFactory(), std::span(reinterpret_cast<const uint8_t*>(junk.data()), junk.size()), &err) && !err.empty());
}

RM_TEST(TerrainFinish_SizeForImageRoundsUpToChunks) {
    HeightImage img;
    img.width = 257, img.height = 129;
    TerrainSize s = SizeForImage(img, 2.f, -5.f, 300.f);
    CHECK(s.chunksX == 4 && s.chunksZ == 2 && s.cell == 2.f && s.low == -5.f && s.high == 300.f);
    img.width = img.height = 100;  // 99 マス -> 2 区画 (引き伸ばす)
    s = SizeForImage(img, 1.f, 0.f, 1.f);
    CHECK(s.chunksX == 2 && s.chunksZ == 2);
    img.width = img.height = 100000;  // 上限
    s = SizeForImage(img, 1.f, 0.f, 1.f);
    CHECK(s.chunksX == kMaxChunksPerSide && s.chunksZ == kMaxChunksPerSide);
}

RM_TEST(TerrainFinish_GrassSwayFollowsWind) {
    // 0: 揺らさない。
    const GrassSway none = SwayOf({10, 0}, 0.f);
    CHECK(none.bend.x == 0 && none.bend.y == 0);
    // 風の向きへ曲げる。強いほど強く速い (kWindFull で頭打ち)。
    const GrassSway calm = SwayOf({0, 0}, 1.f), breeze = SwayOf({0, 3}, 1.f), gale = SwayOf({0, -30}, 1.f), full = SwayOf({kWindFull, 0}, 1.f);
    CHECK(calm.bend.x > 0 && calm.bend.y > 0);  // 無風でも少し
    CHECK(breeze.bend.x == 0 && breeze.bend.y > 0);
    CHECK(gale.bend.x == 0 && gale.bend.y < 0);
    CHECK(std::fabs(gale.bend.y) > breeze.bend.y && gale.speed > breeze.speed && breeze.speed > calm.speed);
    CHECK(Close(std::fabs(gale.bend.y), full.bend.x, 1e-6f) && Close(gale.speed, full.speed, 1e-6f));
    // 半分の強さは半分。
    CHECK(Close(SwayOf({0, 3}, 0.5f).bend.y, breeze.bend.y * 0.5f, 1e-6f));
    // 壊れた数でも揺らさないだけ。
    const GrassSway bad = SwayOf({std::nanf(""), 0}, 1.f);
    CHECK(std::isfinite(bad.bend.x) && std::isfinite(bad.bend.y));
}

RM_TEST(TerrainFinish_GrassWindUsesWeatherFirstThenTheOwnWind) {
    // 天候の風があればそれ。
    const Vec2 w = GrassWind({3, -4}, 10.f, 90.f);
    CHECK(w.x == 3 && w.y == -4);
    // 無ければ自分の風: 0 度は +Z、90 度は +X、強さはその長さ。
    const Vec2 z = GrassWind({0, 0}, 6.f, 0.f), x = GrassWind({0, 0}, 6.f, 90.f);
    CHECK(Close(z.x, 0.f, 1e-5f) && Close(z.y, 6.f, 1e-5f) && Close(x.x, 6.f, 1e-5f) && Close(x.y, 0.f, 1e-5f));
    // 0・負・数でない: 無風 (SwayOf は少しそよぐだけ)。強すぎる風は 100 m/s まで。
    for (const Vec2 v : {GrassWind({0, 0}, 0.f, 45.f), GrassWind({0, 0}, -3.f, 45.f), GrassWind({0, 0}, std::nanf(""), 45.f),
                         GrassWind({0, 0}, 5.f, std::nanf("")), GrassWind({std::nanf(""), 0}, 0.f, 0.f)}) {
        CHECK(v.x == 0 && v.y == 0);
    }
    const Vec2 big = GrassWind({0, 0}, 1e6f, 0.f);
    CHECK(Close(big.y, 100.f, 1e-3f));
}

RM_TEST(TerrainFinish_BoardCellPicksTheNearestTakenDirection) {
    using namespace rm::space3d;
    const BoardShape b = BoardShapeOf({-2, -0.5f, 1}, {1.5f, 9, 3});
    CHECK(b.radius == 3.f && b.bottom == -0.5f && b.top == 9.f);
    // 向きを変えずに置いた木: 撮った向きから見れば、その四角。
    for (int k = 0; k < kBoardDirections; ++k) {
        const Vec3 d = BoardDirection(k, kBoardDirections);
        CHECK(BoardCell(0, d.x, d.z, kBoardDirections) == k);
        CHECK(BoardCell(0, d.x * 50, d.z * 50, kBoardDirections) == k);  // (長さは何でもよい)
    }
    // 少しずれても一番近い四角。
    CHECK(BoardCell(0, std::sin(0.3f), std::cos(0.3f), 8) == 0);
    CHECK(BoardCell(0, std::sin(-0.3f), std::cos(-0.3f), 8) == 0);
    CHECK(BoardCell(0, std::sin(0.5f), std::cos(0.5f), 8) == 1);
    // 置いた木を回すと、同じカメラからでも木の空間の向きが変わる: 木を yaw 回したら、木の空間で -yaw の向きから見ている
    // (BundlePlace の回し方: x' = cos x + sin z)。90 度回した木を +Z から見ると、木の空間では -X から: 8 方向の 6 番目。
    const float quarter = std::numbers::pi_v<float> / 2;
    CHECK(BoardCell(quarter, 0, 1, 8) == 6);
    CHECK(BoardCell(-quarter, 0, 1, 8) == 2);
    // 真上 (水平の向きが無い): 0 番目。
    CHECK(BoardCell(0, 0, 0, 8) == 0);
    const MeshData quad = BoardQuad();
    CHECK(quad.vertices.size() == 4 && quad.indices.size() == 6 && quad.parts.size() == 1 && quad.parts[0].indexCount == 6);
}

namespace {

// テスト用の GPU (無ければソフトのもの)。
Microsoft::WRL::ComPtr<ID3D11Device> FinishDevice(Microsoft::WRL::ComPtr<ID3D11DeviceContext>& ctx) {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) device.Reset();
    return device;
}

// 絵 (B8G8R8A8) の 1 ピクセル (b, g, r, a)。読めない: 全部 -1。
std::array<int, 4> PixelAt(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* picture, int x, int y) {
    D3D11_TEXTURE2D_DESC td{};
    picture->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &staging))) return {-1, -1, -1, -1};
    ctx->CopyResource(staging.Get(), picture);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return {-1, -1, -1, -1};
    const auto* row = static_cast<const uint8_t*>(map.pData) + static_cast<size_t>(y) * map.RowPitch;
    const std::array<int, 4> out{row[x * 4], row[x * 4 + 1], row[x * 4 + 2], row[x * 4 + 3]};
    ctx->Unmap(staging.Get(), 0);
    return out;
}

}  // namespace

RM_TEST(TerrainFinish_ImpostorIsTakenAndDrawnAsBoards) {
    using namespace rm::space3d;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = FinishDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    // 箱 (-0.5..0.5) を 8 方向から撮る。
    const auto box = r.Upload(ShapeMesh(Shape::Box), &error);
    CHECK(box);
    if (!box) return;
    const auto picture = r.BakeImpostor(*box, {}, kBoardDirections, 64, &error);
    CHECK(picture && picture->width == 64u * kBoardDirections && picture->height == 64 && picture->srgb && picture->levels == 10);
    CHECK(!r.BakeImpostor(*box, {}, 0, 64, &error) && !error.empty());  // 範囲の外
    if (!picture) return;
    // 原点に 1 本、板で描く。
    const auto quad = r.Upload(BoardQuad(), &error);
    const std::array<BundlePlace, 1> one{BundlePlace{}};
    const auto places = r.UploadPlaces(one, &error);
    CHECK(quad && places);
    if (!quad || !places) return;
    DrawMaterial m;
    m.texture = picture;
    m.alpha = AlphaMode::Mask;
    const std::array<DrawMaterial, 1> materials{m};
    BundleDraw bd;
    bd.mesh = quad.get();
    bd.places = places.get();
    bd.count = 1;
    bd.materials = materials;
    bd.min = {-1, -1, -1};
    bd.max = {1, 1, 1};
    bd.boardDirections = kBoardDirections;
    bd.board = BoardShapeOf(box->min, box->max);
    constexpr int kSize = 64;
    RenderFrame f;
    f.width = f.height = kSize;
    f.clear = {0, 0, 0, 0};
    f.projection = Perspective(60, 1, 0.1f, 100);
    f.bundles = std::span<const BundleDraw>(&bd, 1);
    // どの向きから見ても、真ん中に箱の絵 (明るい) があり、横の端には何も無い。
    for (const Vec3 eye : {Vec3{0, 0, -5}, Vec3{5, 0, 0}, Vec3{-3.5f, 0, 3.5f}}) {
        f.view = LookAt(eye, {0, 0, 0}, {0, 1, 0});
        ID3D11Texture2D* shot = r.Render(ctx.Get(), f);
        CHECK(shot && r.LastStats().bundles == 1);
        if (!shot) return;
        const auto middle = PixelAt(device.Get(), ctx.Get(), shot, kSize / 2, kSize / 2);
        const auto side = PixelAt(device.Get(), ctx.Get(), shot, kSize - 3, kSize / 2);
        CHECK(middle[3] > 200 && middle[2] > 60);
        CHECK(side[3] == 0);
    }
}

// CDLOD の地形 (PatchDraw): 地形の絵の高さで持ち上げた格子が真上から見えて、穴の点の三角形は抜ける。粗い絵の四角の書き直しは、
// 次の Render が送る。区画の絵 (段階 10 の残り): 粗い絵 (2 点おき) だけでは穴が粗い三角形で開き、区画の絵を置くとその点の
// 細かさになる (穴を消した区画の絵: 穴が無くなる)。
RM_TEST(TerrainFinish_PatchesDrawTheGroundAndCutHoles) {
    using namespace rm::space3d;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = FinishDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    TerrainData t = Slope();
    for (int pz = 30; pz <= 34; ++pz) {  // 真ん中に穴
        auto c = std::make_shared<TerrainChunk>(*t.chunks[0]);
        if (c->holes.empty()) c->holes.assign(c->heights.size(), 0);
        for (int px = 30; px <= 34; ++px) c->holes[static_cast<size_t>(pz * c->width + px)] = 1;
        c->version = NextChunkVersion();
        t.chunks[0] = std::move(c);
    }
    constexpr int kSize = 64;
    RenderFrame f;
    f.width = f.height = kSize;
    f.clear = {0, 0, 0, 0};
    f.projection = Perspective(60, 1, 0.5f, 1000);
    f.view = LookAt({32, 300, 32}, {32, 0, 32.01f}, {0, 0, 1});
    const PatchBounds bounds = BuildPatchBounds(t);
    LodView v;
    v.eye = {32, 300, 32};
    v.pixelsPerMeter = 0.5f * kSize * f.projection.m[1][1];
    const std::vector<PatchPick> picks = SelectPatches(bounds, t, {0, 0, 0}, v, FrustumOf(f.projection * f.view));
    CHECK(!picks.empty());
    std::vector<PatchNode> nodes;
    for (const bool full : {true, false}) {
        for (const PatchPick& p : picks) {
            if ((p.quads == terrain::kPatchQuads) == full) nodes.push_back({static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(p.step), static_cast<float>(p.quads), p.morphStart, p.morphEnd, 0, 0});
        }
    }
    for (const bool holes : {false, true}) {
        std::vector<uint16_t> heights;
        std::vector<uint8_t> holeBytes, first, second;
        const MapLayout layout = LayoutOf(t);
        PackCoarse(t, layout, {0, 0, layout.coarseX, layout.coarseZ}, holes, heights, holeBytes, first, second);
        TerrainMapsSize size;
        size.width = size.height = 65;
        size.holes = holes;
        const auto field = r.MakeTerrainMaps(size, heights, holeBytes, first, second, &error);
        CHECK(field && field->size.holes == holes && field->coarseWidth == 65);
        TerrainMapsSize wrong = size;
        wrong.height = 64;
        CHECK(!r.MakeTerrainMaps(wrong, heights, holeBytes, first, second, &error) && !error.empty());  // (数が合わない)
        if (!field) return;
        TerrainLook look;
        look.maps = field;
        PatchDraw pd;
        pd.maps = field.get();
        pd.look = &look;
        pd.cell = t.size.cell;
        pd.low = t.size.low;
        pd.high = t.size.high;
        pd.nodes = nodes;
        pd.min = {0, 0, 0};
        pd.max = {64, 100, 64};
        f.patches = std::span<const PatchDraw>(&pd, 1);
        ID3D11Texture2D* shot = r.Render(ctx.Get(), f);
        CHECK(shot && r.LastStats().patches == 1 && r.LastStats().patchNodes == nodes.size());
        if (!shot) return;
        const auto middle = PixelAt(device.Get(), ctx.Get(), shot, kSize / 2, kSize / 2);
        const auto ground = PixelAt(device.Get(), ctx.Get(), shot, kSize / 2 + 3, kSize / 2 + 3);
        const auto corner = PixelAt(device.Get(), ctx.Get(), shot, 1, 1);
        CHECK(ground[3] > 200 && corner[3] == 0);   // (地形の外は何も無い)
        CHECK(holes ? middle[3] == 0 : middle[3] > 200);
        if (!holes) {
            // AO (すき間の影) を入れる: 地形だけの絵でも AO を作り (地形が AO の深度に入る: 0.0.106)、開けた坂は暗くならない
            // (0.0.105 の前は、AO が混ぜ方を戻さず、床の影が黒く塗られて低い地形が真っ黒になった)。
            PostSettings post;
            post.bloom = false;
            post.msaa = false;
            f.post = &post;
            ID3D11Texture2D* plain = r.Render(ctx.Get(), f);
            CHECK(plain && !r.LastStats().ao);
            const auto before = plain ? PixelAt(device.Get(), ctx.Get(), plain, kSize / 2 + 3, kSize / 2 + 3) : std::array<int, 4>{};
            post.ao = true;
            post.aoRadius = 1;
            ID3D11Texture2D* shaded = r.Render(ctx.Get(), f);
            CHECK(shaded && r.LastStats().ao);
            if (shaded) {
                const auto after = PixelAt(device.Get(), ctx.Get(), shaded, kSize / 2 + 3, kSize / 2 + 3);
                const int sumBefore = before[0] + before[1] + before[2], sumAfter = after[0] + after[1] + after[2];
                CHECK(after[3] > 200 && sumBefore > 30);
                CHECK(sumAfter * 10 >= sumBefore * 7);  // (少し暗くなるのはよい。黒くはならない)
            }
            f.post = nullptr;
        }
        // 四角を書き直す: 次の Render が送る。
        std::vector<uint16_t> box(4, 65535);
        field->WriteCoarse(10, 10, 2, 2, box, holes ? std::vector<uint8_t>(4, 0) : std::vector<uint8_t>{}, std::vector<uint8_t>(16, 0), std::vector<uint8_t>(16, 0));
        CHECK(field->Pending() == 1);
        r.Render(ctx.Get(), f);
        CHECK(field->Pending() == 0 && r.LastStats().terrainBoxes == 1);
    }
    // 区画の絵: 粗い絵は 2 点おき (33 x 33)。区画の絵が無いと穴は粗い三角形 (真ん中は抜ける)。穴を消した区画の絵を置くと、
    // 真ん中も地面になる (ピクセルシェーダーが区画の表を引いて区画の絵を読む)。
    {
        MapLayout layout;
        layout.stride = 2;
        layout.coarseX = layout.coarseZ = 33;
        layout.paged = true;
        std::vector<uint16_t> heights;
        std::vector<uint8_t> holeBytes, first, second;
        PackCoarse(t, layout, {0, 0, 33, 33}, true, heights, holeBytes, first, second);
        TerrainMapsSize size;
        size.width = size.height = 65;
        size.stride = 2;
        size.pages = 1;
        size.holes = true;
        const auto maps = r.MakeTerrainMaps(size, heights, holeBytes, first, second, &error);
        CHECK(maps && maps->coarseWidth == 33 && maps->chunksX == 1 && maps->PageOf(0, 0) == GpuTerrainMaps::kNoPage);
        if (!maps) return;
        TerrainLook look;
        look.maps = maps;
        PatchDraw pd;
        pd.maps = maps.get();
        pd.look = &look;
        pd.cell = t.size.cell;
        pd.low = t.size.low;
        pd.high = t.size.high;
        pd.nodes = nodes;
        pd.min = {0, 0, 0};
        pd.max = {64, 100, 64};
        f.patches = std::span<const PatchDraw>(&pd, 1);
        ID3D11Texture2D* coarse = r.Render(ctx.Get(), f);
        CHECK(coarse && PixelAt(device.Get(), ctx.Get(), coarse, kSize / 2, kSize / 2)[3] == 0);
        CHECK(coarse && PixelAt(device.Get(), ctx.Get(), coarse, kSize / 2 + 3, kSize / 2 + 3)[3] > 200);
        TerrainData filled = t;
        auto c = std::make_shared<TerrainChunk>(*filled.chunks[0]);
        c->holes.clear();
        c->version = NextChunkVersion();
        filled.chunks[0] = std::move(c);
        PackPage(filled, 0, 0, true, heights, holeBytes, first, second);
        CHECK(heights.size() == 65u * 65u);
        maps->WritePage(0, heights, holeBytes, first, second);
        maps->SetPage(0, 0, 0);
        CHECK(maps->PageOf(0, 0) == 0 && maps->Pending() == 1);
        ID3D11Texture2D* fine = r.Render(ctx.Get(), f);
        CHECK(fine && r.LastStats().terrainPages == 1 && maps->Pending() == 0);
        CHECK(fine && PixelAt(device.Get(), ctx.Get(), fine, kSize / 2, kSize / 2)[3] > 200);
        // 区画の絵を外すと粗い絵に戻る。
        maps->SetPage(0, 0, GpuTerrainMaps::kNoPage);
        ID3D11Texture2D* back = r.Render(ctx.Get(), f);
        CHECK(back && PixelAt(device.Get(), ctx.Get(), back, kSize / 2, kSize / 2)[3] == 0);
    }
}

// 地形の草: 生やす場所は作業スレッドで作る (docs/FIX_LIST.md 5。大きい区画の細かい草は 1 つで数十 ms かかり、Play のコマが時々
// 40 ms を超えた)。1 回目の Prepare は作るのを待たずに戻り (草はまだ無い・続きがある)、何コマかのうちに全部の区画の草が出る。
// カメラを遠ざけて粗い段で作り直す間も、前の草を描き続ける (草が消えるコマが無い)。
// FIX_LIST 5-f: 遠くの草の葉を減らす量。部品の欄がオフなら遊ぶ人の草の量によらず減らさない。オンなら 高: 減らさない・中・低。
RM_TEST(TerrainFinish_GrassCutFollowsTheFieldThenThePlayer) {
    using game_x_3d::GraphicsQuality;
    using terrain::GrassBladeCut;
    CHECK(game_x_terrain::GrassCutOf(false, GraphicsQuality::Low) == GrassBladeCut::None && game_x_terrain::GrassCutOf(false, GraphicsQuality::Middle) == GrassBladeCut::None);
    CHECK(game_x_terrain::GrassCutOf(true, GraphicsQuality::High) == GrassBladeCut::None);
    CHECK(game_x_terrain::GrassCutOf(true, GraphicsQuality::Middle) == GrassBladeCut::Some && game_x_terrain::GrassCutOf(true, GraphicsQuality::Low) == GrassBladeCut::More);
    CHECK(game_x_terrain::TerrainRenderer{}.grassFewerFar);  // (既定はオン: 前に作った地形も軽くなる)
}

RM_TEST(TerrainFinish_GrassIsMadeInTheBackground) {
    using namespace rm::space3d;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = FinishDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    // 平らな地形 (2 x 2 区画・マス 1 m = 区画 64 m) の全部に草 (濃さ 255)。
    terrain::TerrainSize size;
    size.chunksX = size.chunksZ = 2;
    terrain::TerrainData t = terrain::NewTerrain(size, "土");
    const AssetRef kindRef{"grass-bg-kind"};
    const int id = terrain::AddFoliage(t, kindRef).value_or(0);
    CHECK(id > 0);
    for (auto& slot : t.chunks) {
        auto c = std::make_shared<terrain::TerrainChunk>(*slot);
        const int k = terrain::EnsureChunkFoliage(*c, id);
        const size_t n = c->foliage.size();
        for (size_t p = 0; p < c->heights.size(); ++p) c->density[p * n + static_cast<size_t>(k)] = 255;
        c->version = terrain::NextChunkVersion();
        slot = std::move(c);
    }
    const AssetRef terrainRef{"grass-bg-terrain"};
    CHECK(game_x_terrain::Terrains().Adopt(terrainRef, terrain::WriteTerrainFile(terrain::EncodeTerrain(t)), &error));
    game_production::Scene s;
    s.SetComponentTypes({&reflect::TypeOf<Transform>(), &reflect::TypeOf<game_x_terrain::TerrainRenderer>()});
    const int e = s.Create("地形");
    s.AddComponent(e, reflect::TypeOf<Transform>());
    s.AddComponent(e, reflect::TypeOf<game_x_terrain::TerrainRenderer>());
    auto& tr = *static_cast<game_x_terrain::TerrainRenderer*>(s.Find(e)->FindComponent(reflect::TypeOf<game_x_terrain::TerrainRenderer>().name)->value.Get());
    tr.terrain = terrainRef;
    tr.grassDistance = 400;
    tr.grassCoarseFrom = 10;
    const Mat4 at;  // (原点)
    game_x_3d::WorldMeshesFrame f{s, r};
    f.world = [&](int) { return &at; };
    f.asset = [&](const AssetRef& ref) -> std::optional<std::string> {
        if (ref.guid != kindRef.guid) return std::nullopt;
        return std::string(R"({"kind": "rm_engine.foliage", "format": 1, "shape": "Grass", "grassMake": "Blades", "blades": 4, "spacing": 0.5})");
    };
    f.assetsChange = false;
    f.projection = Perspective(60, 16.f / 9.f, 0.1f, 1000);
    f.viewHeight = 720;
    const auto meshes = game_x_terrain::CreateTerrainMeshes();
    std::vector<MeshDraw> out;
    std::vector<BundleDraw> bundles;
    std::vector<PatchDraw> patches;
    auto frame = [&](Vec3 eye) {
        out.clear();
        bundles.clear();
        patches.clear();
        f.view = LookAt(eye, {64, 0, 64}, {0, 1, 0});
        f.now += 1.0 / 60;
        meshes->Prepare(f, out, bundles, patches);
        uint64_t blades = 0;
        for (const BundleDraw& b : bundles) blades += b.count;
        return blades;
    };
    const Vec3 close{64, 3, 40};
    CHECK(frame(close) == 0 && meshes->Pending());  // (頼んだだけ: 作るのを待たない)
    uint64_t grass = 0;
    for (int i = 0; i < 2000 && (grass == 0 || meshes->Pending()); ++i) {
        grass = frame(close);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(grass > 1000 && !meshes->Pending());
    // 遠ざかる: 区画が粗い段になる。作り直す間も、描く草は 0 にならない。
    const Vec3 away{64, 120, -300};
    bool always = true;
    uint64_t last = 0;
    for (int i = 0; i < 2000; ++i) {
        last = frame(away);
        always = always && last > 0;
        if (!meshes->Pending()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(always && !meshes->Pending());
    CHECK(last > 0 && last < grass);  // (遠くは少なく)
    game_x_terrain::Terrains().Clear();
}
