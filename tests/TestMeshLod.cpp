// 自動の LOD (docs/LOD.md) のテスト: 形を減らす (space3d/editor/MeshSimplify: meshoptimizer)・段を選ぶ・段を混ぜる網目・
// 焼いた形の LODS とエディターのキャッシュの往復・キャッシュの鍵。

#include "Test.h"

#include "core/asset/ImportSettings.h"
#include "rm_engine/space3d/editor/LodInfo.h"
#include "rm_engine/space3d/editor/MeshLodCache.h"
#include "rm_engine/space3d/editor/MeshSimplify.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/MeshLod.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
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
    MeshData small = Grid(10);  // 200 個: 作らない
    MakeLods(small, LodOptions{});
    CHECK(small.lods.empty());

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

RM_TEST(MeshLod_DitherCoversEveryPixelOnce) {
    std::set<float> pattern;
    for (uint32_t y = 0; y < 4; ++y) {
        for (uint32_t x = 0; x < 4; ++x) pattern.insert(DitherAt(x, y));
    }
    CHECK(pattern.size() == 16);
    CHECK(DitherAt(1, 2) == DitherAt(5, 6));  // (4 x 4 で繰り返す)
    for (const float t : {0.f, 0.1f, 0.33f, 0.5f, 0.9f, 1.f}) {
        int incoming = 0;
        for (const float d : pattern) {
            const bool in = DitherKeeps(DitherValue(true, t), d), out = DitherKeeps(DitherValue(false, t), d);
            CHECK(in != out);  // どのピクセルもちょうど一方だけが描く (穴も二重も無い)
            incoming += in ? 1 : 0;
        }
        CHECK(std::abs(incoming - static_cast<int>(std::lround(t * 16))) <= 1);  // 混ぜ具合の分だけ新しい段
    }
    CHECK(DitherKeeps(0, 0.99f));  // 0: 網目なし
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
