// 自動の LOD (docs/LOD.md) のテスト: 形を減らす (space3d/editor/MeshSimplify: meshoptimizer)・段を選ぶ・段を混ぜる網目・
// 焼いた形の LODS とエディターのキャッシュの往復・キャッシュの鍵。

#include "Test.h"

#include "core/asset/ImportSettings.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_x_3d/runtime/GraphicsOptions.h"
#include "rm_engine/space3d/editor/LodInfo.h"
#include "rm_engine/space3d/editor/MeshLodCache.h"
#include "rm_engine/space3d/editor/MeshSimplify.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/MeshLod.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/View.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <tuple>

using namespace rm;
using namespace rm::space3d;

namespace {

// n x n の四角の波打つ面 (三角形 2n²)。x が `seam` 列目より右は別の頂点 (同じ位置・違う UV: 縫い目)。
// `twoParts`: 縫い目の右を材質 1 の部品にする。
MeshData Grid(int n, int seam = -1, bool twoParts = false) {
    MeshData m;
    auto height = [](int x, int z) { return 0.3f * std::sin(static_cast<float>(x) * 0.4f) * std::cos(static_cast<float>(z) * 0.3f); };
    const int cols = n + 1;
    auto add = [&](int x, int z, float u) {
        m.vertices.push_back({{static_cast<float>(x), height(x, z), static_cast<float>(z)}, {0, 1, 0}, {u, static_cast<float>(z) / n}});
        return static_cast<uint32_t>(m.vertices.size() - 1);
    };
    std::vector<uint32_t> left((cols) * (cols)), right((cols) * (cols));
    for (int z = 0; z <= n; ++z) {
        for (int x = 0; x <= n; ++x) {
            const uint32_t a = add(x, z, static_cast<float>(x) / n);
            left[static_cast<size_t>(z * cols + x)] = right[static_cast<size_t>(z * cols + x)] = a;
            if (x == seam) right[static_cast<size_t>(z * cols + x)] = add(x, z, 0.75f + static_cast<float>(x) / n);  // (縫い目の右の側)
        }
    }
    std::vector<uint32_t> a, b;
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            const bool r = seam >= 0 && x >= seam;
            const std::vector<uint32_t>& v = r ? right : left;
            const uint32_t i0 = v[static_cast<size_t>(z * cols + x)], i1 = v[static_cast<size_t>(z * cols + x + 1)];
            const uint32_t i2 = v[static_cast<size_t>((z + 1) * cols + x)], i3 = v[static_cast<size_t>((z + 1) * cols + x + 1)];
            std::vector<uint32_t>& out = twoParts && r ? b : a;
            out.insert(out.end(), {i0, i2, i1, i1, i2, i3});
        }
    }
    m.indices = a;
    m.parts.push_back({0, static_cast<uint32_t>(a.size()), 0});
    if (!b.empty()) {
        m.indices.insert(m.indices.end(), b.begin(), b.end());
        m.parts.push_back({static_cast<uint32_t>(a.size()), static_cast<uint32_t>(b.size()), 1});
    }
    m.materials.resize(twoParts ? 2 : 1);
    ComputeBounds(m);
    return m;
}

// 段 `lod` の部品 `part` の三角形が使う頂点のうち、x が `x` の位置の z の組。
std::set<int> UsedOnColumn(const MeshData& m, int lod, size_t part, float x, bool onlyRightUv = false, bool onlyLeftUv = false) {
    const std::vector<uint32_t>& idx = lod == 0 ? m.indices : m.lods[static_cast<size_t>(lod - 1)].indices;
    const MeshPart& p = lod == 0 ? m.parts[part] : m.lods[static_cast<size_t>(lod - 1)].parts[part];
    std::set<int> out;
    for (uint32_t k = p.firstIndex; k < p.firstIndex + p.indexCount; ++k) {
        const MeshVertex& v = m.vertices[idx[k]];
        if (v.position.x != x) continue;
        const bool rightUv = v.uv.x > 0.74f;
        if ((onlyRightUv && !rightUv) || (onlyLeftUv && rightUv)) continue;
        out.insert(static_cast<int>(v.position.z));
    }
    return out;
}

// テスト用の GPU (無ければソフトのもの)。
Microsoft::WRL::ComPtr<ID3D11Device> TestDevice(Microsoft::WRL::ComPtr<ID3D11DeviceContext>& ctx) {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, &fl, &ctx);
    if (FAILED(hr)) device.Reset();
    return device;
}

// 絵 (B8G8R8A8) の真ん中の `half` x 2 四方のうち、何かが描かれた (アルファが 0 でない) ピクセルの数。
int CoveredAround(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* picture, int half) {
    if (!picture) return -1;
    D3D11_TEXTURE2D_DESC td{};
    picture->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &staging))) return -1;
    ctx->CopyResource(staging.Get(), picture);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return -1;
    int covered = 0;
    const int cx = static_cast<int>(td.Width) / 2, cy = static_cast<int>(td.Height) / 2;
    for (int y = cy - half; y < cy + half; ++y) {
        const auto* row = static_cast<const uint8_t*>(map.pData) + static_cast<size_t>(y) * map.RowPitch;
        for (int x = cx - half; x < cx + half; ++x) covered += row[x * 4 + 3] != 0 ? 1 : 0;
    }
    ctx->Unmap(staging.Get(), 0);
    return covered;
}

// 面 (Grid: x, z が 0..n の y が上の面) の真ん中を真上 `height` から見るフレーム (影・仕上げなし)。
RenderFrame LookDown(float n, float height, std::span<const MeshDraw> meshes, float dt = 0) {
    RenderFrame f;
    f.width = f.height = 128;
    f.view = LookAt({n / 2, height, n / 2}, {n / 2, 0, n / 2}, {0, 0, 1});
    f.projection = Perspective(60, 1, 0.5f, 2000);
    f.clear = {0, 0, 0, 0};
    f.meshes = meshes;
    f.dt = dt;
    return f;
}

}  // namespace

RM_TEST(MeshLod_MakesLevelsNearTheTargets) {
    MeshData m = Grid(40);  // 3200 個
    const std::vector<MeshVertex> vertices = m.vertices;
    MakeLods(m, LodOptions{});
    CHECK(m.lods.size() == 3);
    CHECK(LodsValid(m));
    const float want[3] = {0.5f, 0.25f, 0.12f};
    for (int k = 1; k <= static_cast<int>(m.lods.size()); ++k) {
        const float got = static_cast<float>(LodTriangles(m, k)) / static_cast<float>(LodTriangles(m, 0));
        CHECK(got <= want[k - 1] + 0.02f);  // (目標の数まで減る。少し下回ってもよい)
        CHECK(got >= want[k - 1] * 0.6f);
        CHECK(LodTriangles(m, k) < LodTriangles(m, k - 1));
    }
    CHECK(m.lods[0].screenSize == 0.5f && m.lods[1].screenSize == 0.25f && m.lods[2].screenSize == 0.1f);
    CHECK(m.vertices.size() == vertices.size());  // 頂点は増やさない・変えない (骨の重み・ブレンドシェイプはそのまま効く)
    bool same = true;
    for (size_t i = 0; i < vertices.size(); ++i) same = same && vertices[i].position == m.vertices[i].position && vertices[i].uv == m.vertices[i].uv;
    CHECK(same);
}

RM_TEST(MeshLod_KeepsMaterialBorders) {
    MeshData m = Grid(40, 20, true);  // 縫い目の左が材質 0、右が材質 1 (縫い目の頂点は別)
    MakeLods(m, LodOptions{});
    CHECK(!m.lods.empty());
    CHECK(LodsValid(m));
    for (int k = 1; k <= static_cast<int>(m.lods.size()); ++k) {
        CHECK(m.lods[static_cast<size_t>(k - 1)].parts.size() == 2);
        CHECK(m.lods[static_cast<size_t>(k - 1)].parts[1].material == 1);
        // 部品の縁は動かない: 縫い目の列の頂点は、どの段でも両側で段 0 と同じだけ使われる (材質の間に隙間が開かない)。
        CHECK(UsedOnColumn(m, k, 0, 20) == UsedOnColumn(m, 0, 0, 20));
        CHECK(UsedOnColumn(m, k, 1, 20) == UsedOnColumn(m, 0, 1, 20));
        CHECK(LodTriangles(m, k) < LodTriangles(m, 0));
    }
}

RM_TEST(MeshLod_KeepsUvSeamsClosed) {
    MeshData m = Grid(40, 20, false);  // 1 つの部品の中の UV の縫い目
    MakeLods(m, LodOptions{});
    CHECK(!m.lods.empty());
    // 縫い目の両側 (同じ位置の別の頂点) は同じ所で止まる: 片側だけがつぶれて割れ目にならない。
    for (int k = 1; k <= static_cast<int>(m.lods.size()); ++k) {
        CHECK(UsedOnColumn(m, k, 0, 20, false, true) == UsedOnColumn(m, k, 0, 20, true, false));
        CHECK(!UsedOnColumn(m, k, 0, 20, true, false).empty());
    }
}

RM_TEST(MeshLod_SmallOffAndOwnLevels) {
    MeshData tiny = Grid(10);  // 200 個: 作らない
    MakeLods(tiny, LodOptions{});
    CHECK(tiny.lods.empty());

    MeshData off = Grid(40);
    off.lods.push_back({{0, 1, 2}, {{0, 3, 0}}, 0.f});  // (自分で作った段も、切ると使わない)
    LodOptions no;
    no.on = false;
    MakeLods(off, no);
    CHECK(off.lods.empty());

    MeshData own = Grid(40);  // 自分で作った段 (_LOD1・_LOD2): 作らず、画面の大きさだけ設定のもの
    own.lods.push_back({{0, 1, 2, 2, 1, 3}, {{0, 6, 0}}, 0.f});
    own.lods.push_back({{0, 1, 2}, {{0, 3, 0}}, 0.f});
    LodOptions o;
    o.screen = {0.4f, 0.2f, 0.05f};
    o.cull = 0.01f;
    MakeLods(own, o);
    CHECK(own.lods.size() == 2 && LodTriangles(own, 1) == 2 && LodTriangles(own, 2) == 1);
    CHECK(own.lods[0].screenSize == 0.4f && own.lods[1].screenSize == 0.2f && own.lodCull == 0.01f);
    o.levels = 1;  // 段の数を減らすと削る
    ApplyLodScreens(own, o);
    CHECK(own.lods.size() == 1);
}

RM_TEST(MeshLod_OptionsFromImportSettings) {
    asset::ModelImport imp;
    LodOptions o = LodOptionsOf(imp);
    CHECK(o.on && o.levels == 3 && o.ratio[1] == 0.25f && o.screen[2] == 0.1f && o.cull == 0);
    imp.lodLevels = 9;
    imp.lodRatio1 = -1;
    imp.lodScreen2 = 5;
    imp.lodCull = std::nanf("");
    o = LodOptionsOf(imp);
    CHECK(o.levels == kMaxLods && o.ratio[0] == 0.01f && o.screen[1] == 1.f && o.cull == 0);
}

RM_TEST(MeshLod_SelectsByScreenSize) {
    const float screens[3] = {0.5f, 0.25f, 0.1f};
    CHECK(SelectLod(0.8f, screens, 1) == 0);
    CHECK(SelectLod(0.4f, screens, 1) == 1);
    CHECK(SelectLod(0.2f, screens, 1) == 2);
    CHECK(SelectLod(0.05f, screens, 1) == 3);
    CHECK(SelectLod(0.05f, screens, 1, 0.06f) == -1);  // 消す大きさより小さい
    CHECK(SelectLod(0.4f, std::span<const float>(screens, 1), 1) == 1);  // 段が 1 つ
    CHECK(SelectLod(0.4f, std::span<const float>(), 1) == 0);           // 段が無い
    // 全体の細かさ: 2 (高) は 2 倍の大きさとして選ぶ = 細かい段を遠くまで。0.5 (低) は粗い段を近くから。
    CHECK(SelectLod(0.2f, screens, 2) == 1);
    CHECK(SelectLod(0.4f, screens, 0.5f) == 2);
    // 境目のまわり: 粗い段から細かい段へは 10 % 大きくなってから (ちらちら混ぜ続けない)。
    CHECK(SelectLod(0.52f, screens, 1, 0, 1) == 1);
    CHECK(SelectLod(0.56f, screens, 1, 0, 1) == 0);
    CHECK(SelectLod(0.48f, screens, 1, 0, 0) == 1);  // (粗くなる向きはすぐ)
    CHECK(SelectLod(0.065f, screens, 1, 0.06f, -1) == -1);
    CHECK(SelectLod(0.07f, screens, 1, 0.06f, -1) == 3);
    CHECK(ShadowLod(0, 3) == 1 && ShadowLod(3, 3) == 3 && ShadowLod(0, 0) == 0 && ShadowLod(-1, 3) == -1);
}

RM_TEST(MeshLod_FadesBetweenLevels) {
    LodFade f;
    StepLodFade(f, 1, 1.f / 60);
    CHECK(f.shown == 1 && !f.Fading());  // 最初は混ぜずにその段
    StepLodFade(f, 2, 0.05f);
    CHECK(f.shown == 2 && f.from == 1 && f.Fading() && std::fabs(f.t - 0.25f) < 1e-4f);
    StepLodFade(f, 2, 0.05f);
    CHECK(std::fabs(f.t - 0.5f) < 1e-4f);
    StepLodFade(f, 1, 0.05f);  // 途中で前の段へ戻る: 今の混ぜ具合から逆に
    CHECK(f.shown == 1 && f.from == 2 && std::fabs(f.t - 0.75f) < 1e-4f);
    StepLodFade(f, 1, 0.1f);
    CHECK(f.shown == 1 && !f.Fading() && f.from == -2);
    StepLodFade(f, -1, 0.1f);  // 消える: 前の段だけが網目で薄れていく
    CHECK(f.shown == -1 && f.from == 1 && f.Fading());
    StepLodFade(f, -1, 0.2f);
    CHECK(!f.Fading());
}

RM_TEST(MeshLod_BakedAndCachedRoundTrip) {
    MeshData m = Grid(40, 20, true);
    MakeLods(m, LodOptions{});
    m.lodCull = 0.02f;
    CHECK(m.lods.size() >= 2);
    std::string err;
    const auto back = ReadBakedMesh(WriteBakedMesh(m, {}), &err);
    CHECK(back.has_value());
    if (back) CHECK(back->lods == m.lods && back->lodCull == 0.02f && back->indices == m.indices);
    // 段の番号が頂点の外: 壊れている
    MeshData broken = m;
    broken.lods[0].indices[0] = static_cast<uint32_t>(m.vertices.size());
    CHECK(!ReadBakedMesh(WriteBakedMesh(broken, {}), &err).has_value());
    // 段の無い形は LODS を書かない (前の版で焼いた形と同じバイト列)
    MeshData plain = Grid(10);
    CHECK(WriteBakedMesh(plain, {}).find("LODS") == std::string::npos);

    // キャッシュ: 鍵が合うときだけ読む
    const uint64_t key = LodCacheKey(m, LodOptions{});
    const std::string cached = WriteLodCache(m, key);
    MeshData fresh = Grid(40, 20, true);
    CHECK(!ReadLodCache(cached, key + 1, fresh) && fresh.lods.empty());
    CHECK(ReadLodCache(cached, key, fresh) && fresh.lods == m.lods && fresh.lodCull == 0.02f);
    MeshData other = Grid(30);  // (別の形: 部品が合わない)
    CHECK(!ReadLodCache(cached, key, other) && other.lods.empty());
}

RM_TEST(MeshLod_CacheKeyFollowsTheShapeAndSettings) {
    const MeshData m = Grid(40);
    const LodOptions o;
    const uint64_t key = LodCacheKey(m, o);
    CHECK(LodCacheKey(m, o) == key);
    LodOptions ratio = o;
    ratio.ratio[1] = 0.3f;
    CHECK(LodCacheKey(m, ratio) != key);
    LodOptions screens = o;  // 画面の大きさは鍵に入らない (読んだ後にかける)
    screens.screen[0] = 0.7f;
    screens.cull = 0.1f;
    CHECK(LodCacheKey(m, screens) == key);
    MeshData moved = m;  // .meta の大きさ・向きが変わる = 頂点が変わる
    moved.vertices[5].position.y += 0.5f;
    CHECK(LodCacheKey(moved, o) != key);
}

RM_TEST(MeshLod_CacheFileAndFolder) {
    namespace fs = std::filesystem;
    CHECK(LodCacheFile(L"C:/p/Cache/Meshes", L"C:/p/Assets/a.glb") == LodCacheFile(L"C:/p/Cache/Meshes", L"C:/P/assets/A.GLB"));
    CHECK(LodCacheFile(L"C:/p/Cache/Meshes", L"C:/p/Assets/a.glb") != LodCacheFile(L"C:/p/Cache/Meshes", L"C:/p/Assets/b.glb"));
    CHECK(LodCacheFile(L"C:/p/Cache/Meshes", L"C:/p/Assets/a.glb").extension() == L".rmlod");
    CHECK(ModelLodCacheDir(L"C:/p/Assets/Models/a.glb") == fs::path(L"C:/p/Cache/Meshes"));
    CHECK(ModelLodCacheDir(L"C:/elsewhere/a.glb").empty());
}

RM_TEST(MeshLod_RendererPicksLevels) {
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = TestDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    MeshData m = Grid(40);  // 3200 個。半径 28.3: 画面の大きさは 49 / 高さ くらい
    MakeLods(m, LodOptions{});
    CHECK(m.lods.size() == 3);
    const auto gpu = r.Upload(m, &error);
    CHECK(gpu && gpu->lods.size() == 3);
    if (!gpu || gpu->lods.size() != 3) return;
    MeshDraw d;
    d.mesh = gpu.get();
    const std::span<const MeshDraw> one(&d, 1);
    // 高さ (画面の大きさ) で段が変わり、描く三角形がその段の数になる。
    const float heights[4] = {60, 150, 300, 700};  // 0.82・0.33・0.16・0.07
    for (int k = 0; k < 4; ++k) {
        CHECK(r.Render(ctx.Get(), LookDown(40, heights[k], one)) != nullptr);
        const Renderer::Stats& st = r.LastStats();
        CHECK(st.lodDrawn[static_cast<size_t>(k)] == 1 && st.drawn == 1);
        CHECK(st.triangles == LodTriangles(m, k));
    }
    CHECK(LodTriangles(m, 3) * 4 < LodTriangles(m, 0));  // (一番遠いと 1/4 より少ない)
    // 全体の細かさ: 2 倍細かく (同じ高さで 1 つ細かい段)
    RenderFrame fine = LookDown(40, 300, one);
    fine.lodBias = 2;
    r.Render(ctx.Get(), fine);
    CHECK(r.LastStats().lodDrawn[1] == 1);
    // 段を固定 (メッシュの部品の「段を固定」): 遠くても段 0
    d.lod = 0;
    r.Render(ctx.Get(), LookDown(40, 700, one));
    CHECK(r.LastStats().lodDrawn[0] == 1 && r.LastStats().triangles == LodTriangles(m, 0));
    d.lod = 5;  // (無い段: 一番粗い段)
    r.Render(ctx.Get(), LookDown(40, 60, one));
    CHECK(r.LastStats().lodDrawn[3] == 1);
    d.lod = -1;
    // 消す大きさ: それより小さいと描かない (影も)
    MeshData culled = m;
    culled.lodCull = 0.2f;
    const auto culledGpu = r.Upload(culled, &error);
    CHECK(culledGpu);
    if (!culledGpu) return;
    d.mesh = culledGpu.get();
    r.Render(ctx.Get(), LookDown(40, 300, one));
    CHECK(r.LastStats().lodHidden == 1 && r.LastStats().drawn == 0 && r.LastStats().triangles == 0);
    // 段の無いメッシュは今のまま (段 0)
    const auto plain = r.Upload(Grid(10), &error);
    CHECK(plain && plain->lods.empty());
    if (!plain) return;
    d.mesh = plain.get();
    r.Render(ctx.Get(), LookDown(10, 700, one));
    CHECK(r.LastStats().lodDrawn[0] == 1 && r.LastStats().lodHidden == 0);
}

RM_TEST(MeshLod_RendererFadesWithoutHoles) {
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = TestDevice(ctx);
    CHECK(device);
    if (!device) return;
    Renderer r;
    std::string error;
    CHECK(r.Init(device.Get(), &error));
    if (!r.Ready()) return;
    MeshData m = Grid(40);
    MakeLods(m, LodOptions{});
    m.lodCull = 0.2f;
    const auto gpu = r.Upload(m, &error);
    CHECK(gpu && gpu->lods.size() == 3);
    if (!gpu || gpu->lods.size() != 3) return;
    MeshDraw d;
    d.mesh = gpu.get();
    d.motionId = 7;  // (混ぜるのは動きを覚える番号のある物)
    const std::span<const MeshDraw> one(&d, 1);
    constexpr int kHalf = 10;  // 真ん中の 20 x 20 (高さ 150 で面は真ん中の約 60 ピクセル四方)
    // 最初は混ぜずにその段。
    r.Render(ctx.Get(), LookDown(40, 60, one, 1.f / 60));
    CHECK(r.LastStats().lodDrawn[0] == 1 && r.LastStats().lodFading == 0);
    // 段 0 -> 段 1: 0.1 秒 (半分) の所。2 つの段を網目で描き、合わせると穴が無い。
    ID3D11Texture2D* picture = r.Render(ctx.Get(), LookDown(40, 150, one, 0.1f));
    CHECK(r.LastStats().lodFading == 1 && r.LastStats().lodDrawn[0] == 1 && r.LastStats().lodDrawn[1] == 1);
    CHECK(CoveredAround(device.Get(), ctx.Get(), picture, kHalf) == 4 * kHalf * kHalf);
    // 混ぜ終わると段 1 だけ。
    r.Render(ctx.Get(), LookDown(40, 150, one, 0.15f));
    CHECK(r.LastStats().lodFading == 0 && r.LastStats().lodDrawn[0] == 0 && r.LastStats().lodDrawn[1] == 1);
    // 小さくなって消える: 前の段だけが網目で薄れていく (0.05 秒 = 1/4: 4 分の 3 のピクセルが残る)。
    picture = r.Render(ctx.Get(), LookDown(40, 300, one, 0.05f));
    const int left = CoveredAround(device.Get(), ctx.Get(), picture, 4);  // (高さ 300 で面は真ん中の約 15 ピクセル四方: 8 x 8 を見る)
    CHECK(r.LastStats().lodFading == 1 && r.LastStats().lodHidden == 0);
    CHECK(left == 64 * 3 / 4);  // (4 x 4 の網目の 12 / 16。8 は 4 の倍数)
    r.Render(ctx.Get(), LookDown(40, 300, one, 0.2f));
    CHECK(r.LastStats().lodHidden == 1 && r.LastStats().drawn == 0);
    // サムネイル (dt 0) は混ぜずにすぐその段。
    r.Render(ctx.Get(), LookDown(40, 60, one, 0));
    CHECK(r.LastStats().lodFading == 0 && r.LastStats().lodDrawn[0] == 1);
}

RM_TEST(MeshLod_ExportedModelKeepsLevels) {
    // 書き出しと同じ道: もとのファイル -> LoadMeshWithLods (ExportBake・シーンビュー) -> 焼いた .rmmesh -> ゲームが読む -> GPU。
    // (見本のテンプレートのモデルは三角形が 500 より少なく、check_export では段ができないため、ここで確かめる)
    namespace fs = std::filesystem;
    const fs::path dir = rmtest::TempPath(L"rm_meshlod_export");
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / L"Assets", ec);
    const MeshData grid = Grid(30);  // 1800 個
    {
        std::ofstream obj(dir / L"Assets" / L"grid.obj");
        for (const MeshVertex& v : grid.vertices) obj << "v " << v.position.x << ' ' << v.position.y << ' ' << v.position.z << '\n';
        for (size_t i = 0; i + 2 < grid.indices.size(); i += 3) {
            obj << "f " << grid.indices[i] + 1 << ' ' << grid.indices[i + 1] + 1 << ' ' << grid.indices[i + 2] + 1 << '\n';
        }
    }
    const fs::path model = dir / L"Assets" / L"grid.obj";
    const fs::path cache = ModelLodCacheDir(model);
    CHECK(cache == dir / L"Cache" / L"Meshes");
    std::string err;
    const auto mesh = LoadMeshWithLods(model, cache, &err);
    CHECK(mesh.has_value());
    if (!mesh) return;
    CHECK(LodTriangles(*mesh, 0) == 1800 && mesh->lods.size() == 3);
    CHECK(fs::exists(LodCacheFile(cache, model)));
    const auto again = LoadMeshWithLods(model, cache, &err);  // (2 回目はキャッシュから: 同じ段)
    CHECK(again && again->lods == mesh->lods);
    const auto game = ReadBakedMesh(WriteBakedMesh(*mesh, {}), &err);
    CHECK(game && game->lods == mesh->lods);
    if (!game) return;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const auto device = TestDevice(ctx);
    if (device) {
        Renderer r;
        if (r.Init(device.Get(), &err)) {
            const auto gpu = r.Upload(*game, &err);
            CHECK(gpu && gpu->lods.size() == 3);
        }
    }
    fs::remove_all(dir, ec);
}

RM_TEST(MeshLod_OwnLevelsFromNames) {
    // 名前の決まり (Unity・Unreal と同じ): _LOD1 … で終わる物。大文字と小文字は区別しない・後ろの .001 は見ない。
    CHECK(LodOfName("Rock_LOD1") == 1 && LodOfName("rock_lod2") == 2 && LodOfName("Tree_LOD3.001") == 3);
    CHECK(LodOfName("Rock") == 0 && LodOfName("Rock_LOD0") == 0 && LodOfName("LOD1") == 0 && LodOfName("Rock_LODX") == 0 && LodOfName("") == 0);
    // OBJ: o Rock (2 つの材質・四角 2 つ) と o Rock_LOD1 (四角 1 つ・材質 b だけ) と o Rock_LOD2 (材質 c: 段 0 に無い)。
    const char* obj =
        "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 2 0 0\nv 2 1 0\n"
        "o Rock\nusemtl a\nf 1 2 3 4\nusemtl b\nf 2 5 6 3\n"
        "o Rock_LOD1\nusemtl b\nf 1 5 6 4\n"
        "o Rock_LOD2\nusemtl c\nf 1 5 6\n";
    std::string err;
    const auto m = ParseObj(obj, &err);
    CHECK(m.has_value());
    if (!m) return;
    CHECK(m->indices.size() == 12 && m->parts.size() == 2);  // (段 0 は Rock だけ)
    CHECK(m->lods.size() == 1 && LodsValid(*m));  // (_LOD2 は段 0 に無い材質だけ: 段にならない)
    if (m->lods.size() != 1) return;
    const MeshLod& l = m->lods[0];
    CHECK(l.parts.size() == 2 && l.parts[0].indexCount == 0 && l.parts[1].indexCount == 6);  // (材質 b の部品にそろう)
    CHECK(l.parts[1].material == m->parts[1].material);
    CHECK(std::find(m->warnings.begin(), m->warnings.end(), "LOD 2 の三角形のうち、LOD 0 に無い材質のものは使いません") != m->warnings.end());
    // 段 0 が無い (全部 _LOD1 から): 一番細かい段が段 0 になる。
    const auto only = ParseObj("v 0 0 0\nv 1 0 0\nv 1 1 0\no A_LOD1\nf 1 2 3\no A_LOD2\nf 1 3 2\n", &err);
    CHECK(only && only->indices.size() == 3 && only->lods.size() == 1);
    // 自分で作った段は自動では作り直さない (画面の大きさだけ設定の物)。
    MeshData own = *m;
    LodOptions o;
    o.screen[0] = 0.4f;
    MakeLods(own, o);
    CHECK(own.lods.size() == 1 && own.lods[0].indices == l.indices && own.lods[0].screenSize == 0.4f);
}

RM_TEST(MeshLod_PlayerOptionsAndQuality) {
    using namespace rm::game_production;
    using namespace rm::game_x_3d;
    // 3D のゲームが差し出すのと同じ組 (Register.cpp): 遊ぶ人がまだ選んでいなければゲームの設定に一番近い画質。
    static const PlayerOptionGroup kGroup{kGraphicsOptionGroup, &reflect::TypeOf<GraphicsOptions>, [](const GameSettings& g) -> const void* {
        thread_local GraphicsOptions d;
        d = GraphicsDefaultsOf(g.graphics);
        return &d;
    }};
    GameSettings game;
    game.graphics.lodDetail = 1.2f;
    // options.json の "groups" の "graphics"。知らない組・知らないキーは書き戻す (憲法 6)。
    PlayerOptions p;
    p.Start({&kGroup}, &game);
    CHECK(p.Get<GraphicsOptions>() && p.Get<GraphicsOptions>()->quality == GraphicsQuality::Middle);  // (1.2 に一番近いのは中)
    CHECK(p.Read(R"({"kind":"rm_engine.player_options","format":1,"groups":{"accessibility":{"textScale":1.5},"graphics":{"quality":"Low","future":7}}})"));
    CHECK(p.Get<GraphicsOptions>()->quality == GraphicsQuality::Low);
    CHECK(p.SetField(kGraphicsOptionGroup, "quality", json::Value("High")));
    const auto back = json::Parse(p.Write());
    CHECK(back.has_value());
    if (!back) return;
    const json::Value& groups = back->Get("groups");
    CHECK(groups.Get("graphics").Get("quality").AsString() == "High" && groups.Get("graphics").Get("future").AsInt() == 7);
    CHECK(groups.Get("accessibility").Get("textScale").AsDouble() == 1.5);
    // ファイル: 書いて読む (無いファイル: 既定のまま)。
    const std::filesystem::path dir = rmtest::TempPath(L"rm_player_options");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    CHECK(SavePlayerOptions(p, dir));
    PlayerOptions read;
    read.Start({&kGroup}, &game);
    CHECK(LoadPlayerOptions(read, dir) && read.Get<GraphicsOptions>()->quality == GraphicsQuality::High);
    PlayerOptions none;
    none.Start({&kGroup}, &game);
    CHECK(LoadPlayerOptions(none, dir / L"none") && none.Get<GraphicsOptions>()->quality == GraphicsQuality::Middle);
    std::filesystem::remove_all(dir, ec);
    // 全体の細かさ: 作る人の値。「遊ぶ人に選ばせる」なら遊ぶ人の画質 (低 0.5・中 1・高 2)。
    GraphicsSettings& s = game.graphics;
    CHECK(LodBiasOf(s, &p) == 1.2f);  // (選ばせない)
    s.playerChooses = true;
    CHECK(LodBiasOf(s, &p) == 2.f);
    CHECK(LodBiasOf(s, &none) == 1.f);  // (まだ選んでいない: 1.2 に一番近い「中」)
    // 草の量 (FIX_LIST 5-f): 選ばせるときだけ遊ぶ人の物。まだ選んでいない・読んでいない・選ばせない: 中。
    CHECK(p.Get<GraphicsOptions>()->grass == GraphicsQuality::Middle && none.Get<GraphicsOptions>()->grass == GraphicsQuality::Middle);
    CHECK(p.SetField(kGraphicsOptionGroup, "grass", json::Value("Low")));
    CHECK(GrassOf(s, &p) == GraphicsQuality::Low && GrassOf(s, &none) == GraphicsQuality::Middle && GrassOf(s, nullptr) == GraphicsQuality::Middle);
    s.playerChooses = false;
    CHECK(GrassOf(s, &p) == GraphicsQuality::Middle);
    s.playerChooses = true;
    const PlayerOptions empty;
    CHECK(LodBiasOf(s, nullptr) == 1.2f && LodBiasOf(s, &empty) == 1.2f);  // (読んでいない・画質の組が無い)
    s.lodDetail = 1.5f;  // (比で見ると 1 より 2 に近い: 高)
    CHECK(GraphicsDefaultsOf(s).quality == GraphicsQuality::High);
    s.lodDetail = 9;
    CHECK(LodBiasOf(s, nullptr) == 2.f);  // (幅の外はそろえる)
    CHECK(GraphicsDefaultsOf(s).quality == GraphicsQuality::High);
    s.lodDetail = 0.6f;
    CHECK(GraphicsDefaultsOf(s).quality == GraphicsQuality::Low);
}

RM_TEST(RenderScale_PlayersChoiceOverTheGames) {
    using namespace rm::game_production;
    using namespace rm::game_x_3d;
    static const PlayerOptionGroup kGroup{kGraphicsOptionGroup, &reflect::TypeOf<GraphicsOptions>, [](const GameSettings& g) -> const void* {
        thread_local GraphicsOptions d;
        d = GraphicsDefaultsOf(g.graphics);
        return &d;
    }};
    GameSettings game;
    CHECK(RenderScaleOf(game.graphics, nullptr) == 100);
    game.graphics.renderScale = 75;
    PlayerOptions p;
    CHECK(RenderScaleOf(game.graphics, &p) == 75);  // (画質の組が無い)
    p.Start({&kGroup}, &game);
    CHECK(RenderScaleOf(game.graphics, &p) == 75);  // (まだ選んでいない)
    CHECK(!game.graphics.playerChooses && p.SetField(kGraphicsOptionGroup, "renderScale", json::Value(50.0)));
    CHECK(RenderScaleOf(game.graphics, &p) == 50);  // (「画質を選ばせる」がオフでも)
    CHECK(p.SetField(kGraphicsOptionGroup, "renderScale", json::Value(5.0)) && RenderScaleOf(game.graphics, &p) == 50);
    game.graphics.renderScale = 400;
    CHECK(RenderScaleOf(game.graphics, nullptr) == 100);
    CHECK(ScaledPixels(1920, 100) == 1920 && ScaledPixels(1920, 50) == 960 && ScaledPixels(1080, 67) == 724 && ScaledPixels(1, 50) >= 1 && ScaledPixels(0, 50) == 1);
}

RM_TEST(MeshLod_BigModelIsQuick) {
    // 取り込みの目安 (docs/LOD.md 4 章): 10 万三角形を 1 秒以内 (Release。Debug は遅いので見るだけ)。
    MeshData m = Grid(224);  // 100352 個
    const auto start = std::chrono::steady_clock::now();
    MakeLods(m, LodOptions{});
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("  (LOD: %zu triangles -> %zu / %zu / %zu in %.3f s)\n", LodTriangles(m, 0), LodTriangles(m, 1), LodTriangles(m, 2),
                LodTriangles(m, 3), seconds);
    CHECK(m.lods.size() == 3);
#ifdef NDEBUG
    CHECK(seconds < 1.0);
#endif
}
