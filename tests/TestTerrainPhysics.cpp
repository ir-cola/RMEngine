// 地形の段階 3 (歩ける。docs/TERRAIN.md 5-5・5-6・8 章): 地形 × 物理 (区画ごとの Jolt の高さの格子) で、描く三角形と当たる
// 三角形が同じこと (同じ (x, z) で HeightAt と下向きの光線の高さ・穴は光線が抜ける・端の区画の縁の外は当たらない: Jolt の点の数の
// 切り上げ)・キャラクターが立って坂を歩く・球が坂を転がる・穴に落ちる・変わった区画だけ版が変わる、口 ground (地面の高さと向き・
// 重なりは一番高い物)・スクリプトの RMTerrain.h・天候 × 気候が濡れの地図のマスを地面の高さで聞く。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/climate/runtime/Climate.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/Ground.h"
#include "rm_engine/game_x_terrain/runtime/Register.h"
#include "rm_engine/game_x_terrain/runtime/ScriptTerrain.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/game_x_terrain/runtime/sdk/RMTerrainAbi.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/ScriptPhysics.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"
#include "rm_engine/terrain_x_physics/runtime/Register.h"
#include "rm_engine/terrain_x_physics/runtime/TerrainShapes.h"
#include "rm_engine/weather/runtime/Weather.h"
#include "rm_engine/weather_x_climate/runtime/Register.h"
#include "rm_engine/climate/runtime/ClimateGround.h"
#include "rm_engine/climate_x_3d/runtime/Register.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace rm;
using namespace rm::terrain;
using game_production::Scene;
using game_x_terrain::Terrains;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

constexpr float kStep = 1.f / 60.f;
const Vec3 kGravity{0, -9.81f, 0};

// 点 (px, pz) の高さを `height` で決めた地形 (16 ビットに丸めた値: ファイルと同じ)。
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

// 点 (px0..px1, pz0..pz1) を穴に。
void Punch(TerrainData& t, int px0, int pz0, int px1, int pz1) {
    for (int pz = pz0; pz <= pz1; ++pz) {
        for (int px = px0; px <= px1; ++px) {
            const int index = t.OwnerOf(px, pz);
            auto c = std::make_shared<TerrainChunk>(*t.chunks[static_cast<size_t>(index)]);
            if (c->holes.empty()) c->holes.assign(c->heights.size(), 0);
            c->holes[static_cast<size_t>((pz - c->z * kChunkCells) * c->width + (px - c->x * kChunkCells))] = 1;
            c->version = NextChunkVersion();
            t.chunks[static_cast<size_t>(index)] = std::move(c);
        }
    }
}

template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}

template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id);
}

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_terrain::TerrainRenderer>(), &reflect::TypeOf<physics::Rigidbody>(),
                         &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Character>()});
    return s;
}

// 地形を置き場に入れ (ファイルの形を通す)、それを指す部品「地形」のエンティティを `origin` に置く。
int PlaceTerrain(Scene& s, const TerrainData& t, const std::string& guid, Vec3 origin) {
    const AssetRef ref{guid};
    std::string err;
    CHECK(Terrains().Adopt(ref, WriteTerrainFile(EncodeTerrain(t)), &err));
    const int id = s.Create("地形");
    Add<space3d::Transform>(s, id).position = origin;
    Add<game_x_terrain::TerrainRenderer>(s, id).terrain = ref;
    return id;
}

const TerrainData& Stored(const std::string& guid) { return Terrains().Loaded(AssetRef{guid})->data; }

void Run(physics::PhysicsWorld& w, Scene& s, const RuntimeRegistry& registry, int steps) {
    for (int i = 0; i < steps; ++i) w.Step(s, kStep, kGravity, nullptr, nullptr, &registry);
}

std::optional<float> DownHit(const physics::PhysicsWorld& w, float x, float z, int* entity = nullptr, Vec3* normal = nullptr) {
    const auto hit = w.Raycast({x, 1000.f, z}, {0, -1, 0}, 3000.f);
    if (!hit) return std::nullopt;
    if (entity) *entity = hit->entity;
    if (normal) *normal = hit->normal;
    return hit->point.y;
}

}  // namespace

// 描く三角形 (HeightAt) と当たる三角形 (Jolt の高さの格子) が、同じ (x, z) で同じ高さ。マスの対角線のすぐ両側・区画の境目・
// 穴の縁 (片方の三角形だけ残るマス) も。穴は光線が抜け、地形の外・端の区画の縁の外 (Jolt が点の数を 65 -> 68 に切り上げた所)
// には当たらない。
RM_TEST(TerrainPhysics_CollisionMatchesTheDrawnTriangles) {
    Terrains().Clear();
    TerrainData t = MakeTerrain({1.5f, 2, 2, -50.f, 150.f}, [](int px, int pz) {
        return 8.f * std::sin(static_cast<float>(px) * 0.29f) + 5.f * std::cos(static_cast<float>(pz) * 0.17f) + 0.37f * static_cast<float>((px * 7 + pz * 3) % 11);
    });
    Punch(t, 20, 30, 23, 32);  // (区画 0 の中)
    Punch(t, 64, 40, 64, 41);  // (区画の境目の列: 両側の区画の三角形が消える)
    Punch(t, 100, 64, 101, 64);
    const Vec3 origin{-40.f, 7.5f, 25.f};
    Scene s = NewScene();
    const int terrainId = PlaceTerrain(s, t, "a1b2c3d4e5f60718293a4b5c6d7e8f90", origin);
    const TerrainData& d = Stored("a1b2c3d4e5f60718293a4b5c6d7e8f90");
    RuntimeRegistry registry;
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld w;
    Run(w, s, registry, 1);
    CHECK(w.StaticPieces() == 4);
    int checked = 0, holes = 0, bad = 0;
    const float fractions[][2] = {{0.1f, 0.2f}, {0.5f, 0.49f}, {0.49f, 0.5f}, {0.9f, 0.88f}, {0.88f, 0.9f}, {0.3f, 0.7f}, {0.7f, 0.3f}, {0.02f, 0.97f}};
    for (int ci = 0; ci < 128; ci += 3) {
        for (int cj = 0; cj < 128; cj += 5) {
            for (const auto& f : fractions) {
                const float lx = (static_cast<float>(ci) + f[0]) * d.size.cell, lz = (static_cast<float>(cj) + f[1]) * d.size.cell;
                const std::optional<float> drawn = HeightAt(d, lx, lz);
                int entity = 0;
                Vec3 normal;
                const std::optional<float> hit = DownHit(w, origin.x + lx, origin.z + lz, &entity, &normal);
                if (!drawn) {
                    ++holes;
                    if (hit) ++bad;
                    continue;
                }
                ++checked;
                if (!hit || !Near(*hit, origin.y + *drawn, 0.015f) || entity != terrainId) {
                    ++bad;
                    continue;
                }
                const Vec3 n = *NormalAt(d, lx, lz);
                if (n.x * normal.x + n.y * normal.y + n.z * normal.z < 0.999f) ++bad;
            }
        }
    }
    CHECK(bad == 0);
    CHECK(checked > 2000 && holes > 0);
    // 穴の真ん中は抜ける。穴の縁で片方の三角形だけ残るマス (点 (19, 30) が穴でない側) は当たる。
    CHECK(!DownHit(w, origin.x + 21.5f * 1.5f, origin.z + 31.f * 1.5f));
    CHECK(!DownHit(w, origin.x + 64.f * 1.5f, origin.z + 40.5f * 1.5f));
    // 地形の外・端の区画の縁の外 (Jolt が足した点) には当たらない。縁のすぐ内は当たる。
    const float width = d.Width(), depth = d.Depth();
    CHECK(DownHit(w, origin.x + width - 0.2f, origin.z + 10.f).has_value());
    CHECK(DownHit(w, origin.x + 10.f, origin.z + depth - 0.2f).has_value());
    CHECK(!DownHit(w, origin.x + width + 0.3f, origin.z + 10.f));
    CHECK(!DownHit(w, origin.x + width + 3.f * d.size.cell, origin.z + 10.f));
    CHECK(!DownHit(w, origin.x + 10.f, origin.z + depth + 2.f));
    CHECK(!DownHit(w, origin.x - 0.3f, origin.z + 10.f));
    // 地形のエンティティを動かすと、当たりも付いてくる (場所だけ: 回しても軸にそろったまま)。
    Get<space3d::Transform>(s, terrainId).position = {origin.x + 5.f, origin.y + 1.f, origin.z};
    Get<space3d::Transform>(s, terrainId).rotation = {0, 30, 0};
    Run(w, s, registry, 1);
    const auto moved = DownHit(w, origin.x + 5.f + 40.25f, origin.z + 60.6f);
    CHECK(moved && Near(*moved, origin.y + 1.f + *HeightAt(d, 40.25f, 60.6f), 0.015f));
    Terrains().Clear();
}

// キャラクターが地形に立ち、ゆるい坂を歩いて登る。球が坂を転がり落ちる (地面を抜けない)。穴の上の箱は落ちる。
RM_TEST(TerrainPhysics_CharacterWalksBallRollsBoxFallsThroughHoles) {
    Terrains().Clear();
    // 平ら (高さ 3) -> x = 40 から 0.2 の坂 -> x = 80 から 0.5 の坂。
    TerrainData t = MakeTerrain({1.f, 2, 2, -50.f, 150.f}, [](int px, int) {
        if (px < 40) return 3.f;
        if (px < 80) return 3.f + 0.2f * static_cast<float>(px - 40);
        return 11.f + 0.5f * static_cast<float>(px - 80);
    });
    Punch(t, 10, 100, 16, 106);
    const Vec3 origin{-20.f, 1.f, -30.f};
    Scene s = NewScene();
    PlaceTerrain(s, t, "0f1e2d3c4b5a69788796a5b4c3d2e1f0", origin);
    const TerrainData& d = Stored("0f1e2d3c4b5a69788796a5b4c3d2e1f0");
    auto ground = [&](float wx, float wz) { return origin.y + *HeightAt(d, wx - origin.x, wz - origin.z); };
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero).position = {origin.x + 36.f, origin.y + 5.f, origin.z + 50.f};
    Add<physics::Character>(s, hero);
    const int ball = s.Create("ball");
    Add<space3d::Transform>(s, ball).position = {origin.x + 100.f, origin.y + 21.f + 0.8f, origin.z + 20.f};
    physics::Collider& bc = Add<physics::Collider>(s, ball);
    bc.shape = physics::Shape::Sphere;
    bc.radius = 0.5f;
    Add<physics::Rigidbody>(s, ball).motion = physics::Motion::Dynamic;
    const int faller = s.Create("faller");
    Add<space3d::Transform>(s, faller).position = {origin.x + 13.f, origin.y + 5.f, origin.z + 103.f};
    Add<physics::Collider>(s, faller).size = {0.4f, 0.4f, 0.4f};
    Add<physics::Rigidbody>(s, faller).motion = physics::Motion::Dynamic;
    const int lander = s.Create("lander");
    Add<space3d::Transform>(s, lander).position = {origin.x + 25.f, origin.y + 5.f, origin.z + 103.f};
    Add<physics::Collider>(s, lander).size = {0.4f, 0.4f, 0.4f};
    Add<physics::Rigidbody>(s, lander).motion = physics::Motion::Dynamic;
    RuntimeRegistry registry;
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld w;
    const float ballX0 = Get<space3d::Transform>(s, ball).position.x;
    Run(w, s, registry, 90);
    // 立った: 足元 = 地面。
    const Vec3 standing = Get<space3d::Transform>(s, hero).position;
    CHECK(w.Grounded(hero) && Near(standing.y, ground(standing.x, standing.z), 0.05f));
    // 歩いて坂を登る (2 m/s で 3 秒: 平ら -> 0.2 の坂)。
    CHECK(w.Move(s, hero, {2, 0, 0}));
    Run(w, s, registry, 180);
    const Vec3 walked = Get<space3d::Transform>(s, hero).position;
    CHECK(walked.x > origin.x + 40.5f && Near(walked.x, origin.x + 42.f, 0.5f));
    CHECK(w.Grounded(hero) && Near(walked.y, ground(walked.x, walked.z), 0.1f) && walked.y > origin.y + 3.05f);
    const auto normal = w.GroundNormal(hero);
    CHECK(normal && normal->y > 0.95f && normal->x < -0.1f);  // (坂の向き: +X が高い)
    // 球は坂を下 (-X) へ転がり、地面の上にいる。
    const Vec3 b = Get<space3d::Transform>(s, ball).position;
    CHECK(b.x < ballX0 - 2.f && b.y > ground(b.x, b.z) + 0.2f && b.y < ground(b.x, b.z) + 2.f);
    // 穴の上の箱は地面より下へ落ち、穴の無い所の箱は地面に乗る。
    CHECK(Get<space3d::Transform>(s, faller).position.y < origin.y + 3.f - 5.f);
    const Vec3 l = Get<space3d::Transform>(s, lander).position;
    CHECK(Near(l.y, ground(l.x, l.z) + 0.2f, 0.05f));
    Terrains().Clear();
}

// 物理の口 static_shapes の高さの格子 (地形を通さずに): 小さな格子 (点 3 x 3) も作れ、マスの材質の番号が光線で戻り、持ち主の
// 大きさを掛ける (場所だけでない持ち主)。カプセルも当たる。
RM_TEST(PhysicsStatic_HeightGridMaterialsAndCapsules) {
    struct Source final : physics::StaticShapeSource {
        int owner = 0;
        std::shared_ptr<const physics::StaticGeometry> geometry;
        void Collect(const Scene&, const game_production::AssetAccess*, std::vector<physics::StaticOwner>& out) override {
            physics::StaticOwner o;
            o.entity = owner;
            o.pieces.push_back({1, 1, geometry});
            out.push_back(std::move(o));
        }
    };
    static Source* made = nullptr;
    static const physics::StaticShapesInfo info{[]() -> std::unique_ptr<physics::StaticShapeSource> {
        auto s = std::make_unique<Source>();
        made = s.get();
        return s;
    }};
    Scene s = NewScene();
    const int owner = s.Create("持ち主");
    space3d::Transform& tr = Add<space3d::Transform>(s, owner);
    tr.position = {100.f, 0.f, 0.f};
    tr.scale = {2.f, 1.f, 2.f};
    auto g = std::make_shared<physics::StaticGeometry>();
    physics::StaticHeightGrid grid;
    grid.samples = 3;
    grid.cell = 1.f;
    grid.heights = {0, 0, 0, 0, 1, 0, 0, 0, 0};
    grid.materials = {0, 1, 2, 3};  // (マス (0, 0)、(1, 0)、(0, 1)、(1, 1))
    g->heightGrids.push_back(grid);
    g->capsules.push_back({{10.f, 2.f, 10.f}, 1.f, 0.5f});
    RuntimeRegistry registry;
    registry.Contribute(physics::kStaticShapesPoint, info);
    physics::PhysicsWorld w;
    w.Step(s, 0.f, kGravity, nullptr, nullptr, &registry);
    CHECK(made != nullptr);
    if (!made) return;
    made->owner = owner;
    made->geometry = g;
    w.Step(s, kStep, kGravity, nullptr, nullptr, &registry);
    CHECK(w.StaticPieces() == 1);
    // 大きさ 2 倍: 格子は x, z = 100..104 と 0..4、真ん中の点 (102, 2) の高さ 1。
    const auto down = [&](float x, float z) { return w.Raycast({x, 50.f, z}, {0, -1, 0}, 100.f); };
    const auto a = down(100.5f, 1.5f), b = down(103.5f, 0.5f), c = down(100.5f, 3.5f), d = down(103.5f, 3.4f);
    CHECK(a && b && c && d && a->entity == owner);
    if (a && b && c && d) CHECK(a->material == 0 && b->material == 1 && c->material == 2 && d->material == 3);
    const auto top = down(102.f, 2.f);
    CHECK(top && Near(top->point.y, 1.f, 0.01f));
    CHECK(!down(104.5f, 2.f) && !down(99.5f, 2.f));
    // カプセル (大きさを掛けた所: 120, 2, 20。半径 1・円柱の部分の半分 1): 上の端は 4。
    const auto cap = down(120.f, 20.f);
    CHECK(cap && Near(cap->point.y, 4.f, 0.02f) && cap->material == -1);
}

// 既定の大きさ (8 x 8 区画・512 m) の地形の当たりを作る時間 (Play の始めの 1 回)。数を表示する (物理の箱 1000 個と同じ)。
RM_TEST(TerrainPhysics_DefaultTerrainBuildTime) {
    Terrains().Clear();
    const TerrainData t = NewTerrain({}, "土");
    Scene s = NewScene();
    PlaceTerrain(s, t, "77777777777777777777777777777777", {-256.f, 0.f, -256.f});
    RuntimeRegistry registry;
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld w;
    Run(w, s, registry, 1);  // (Jolt を 1 度だけ用意する分を外す: 空のシーンでもう 1 つ)
    physics::PhysicsWorld fresh;
    const auto t0 = std::chrono::steady_clock::now();
    Run(fresh, s, registry, 1);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  terrain physics: 8 x 8 chunks (64 height fields of 65 x 65) built in %.1f ms\n", ms);
    CHECK(fresh.StaticPieces() == 64 && DownHit(fresh, 0.5f, 0.5f).has_value());
    Terrains().Clear();
}

// 区画の形の版: 区画は自分と東・北・北東の区画の点を読むので、その版が変わったときだけ変わる。物理は版の変わった区画を作り直す。
RM_TEST(TerrainPhysics_RebuildsOnlyChunksWhoseGridChanged) {
    Terrains().Clear();
    TerrainData t = MakeTerrain({1.f, 3, 2, -50.f, 150.f}, [](int px, int pz) { return 0.05f * static_cast<float>(px + pz); });
    const uint64_t before[2][3] = {{terrain_x_physics::ChunkGridVersion(t, 0, 0), terrain_x_physics::ChunkGridVersion(t, 1, 0), terrain_x_physics::ChunkGridVersion(t, 2, 0)},
                                   {terrain_x_physics::ChunkGridVersion(t, 0, 1), terrain_x_physics::ChunkGridVersion(t, 1, 1), terrain_x_physics::ChunkGridVersion(t, 2, 1)}};
    Punch(t, 70, 70, 70, 70);  // (区画 (1, 1) の点)
    CHECK(terrain_x_physics::ChunkGridVersion(t, 1, 1) != before[1][1] && terrain_x_physics::ChunkGridVersion(t, 0, 1) != before[1][0] &&
          terrain_x_physics::ChunkGridVersion(t, 0, 0) != before[0][0] && terrain_x_physics::ChunkGridVersion(t, 1, 0) != before[0][1]);
    CHECK(terrain_x_physics::ChunkGridVersion(t, 2, 0) == before[0][2] && terrain_x_physics::ChunkGridVersion(t, 2, 1) == before[1][2]);
    // 形: 65 x 65 点・マス・区画の角・穴。全部が穴の区画は形が無い (物体を作らない)。
    const physics::StaticGeometry g = terrain_x_physics::ChunkGeometry(t, 1, 1);
    CHECK(g.heightGrids.size() == 1 && g.heightGrids[0].samples == 65 && g.heightGrids[0].heights.size() == 65u * 65u);
    CHECK(Near(g.heightGrids[0].offset.x, 64.f) && Near(g.heightGrids[0].offset.z, 64.f) && g.heightGrids[0].holes.size() == 65u * 65u);
    CHECK(g.heightGrids[0].holes[6 * 65 + 6] == 1 && Near(g.heightGrids[0].heights[3 * 65 + 2], t.Point(66, 67)));
    TerrainData empty = t;
    Punch(empty, 0, 0, 64, 64);
    CHECK(terrain_x_physics::ChunkGeometry(empty, 0, 0).Empty() && !terrain_x_physics::ChunkGeometry(empty, 1, 0).Empty());
    // 物理: 置き場の区画を替える (筆と同じ: 新しい写しと版) と、次のステップで当たりの高さも変わる。
    Scene s = NewScene();
    const int terrainId = PlaceTerrain(s, t, "5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a", {0, 0, 0});
    RuntimeRegistry registry;
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld w;
    Run(w, s, registry, 1);
    CHECK(w.StaticPieces() == 6);
    const auto low = DownHit(w, 150.5f, 10.5f);
    CHECK(low && Near(*low, *HeightAt(Stored("5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a"), 150.5f, 10.5f), 0.015f));
    game_x_terrain::StoredTerrain& stored = *Terrains().Loaded(AssetRef{"5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a"});
    auto raised = std::make_shared<TerrainChunk>(stored.data.Chunk(2, 0));
    for (float& h : raised->heights) h += 4.f;
    raised->version = NextChunkVersion();
    stored.data.chunks[2] = std::move(raised);
    Run(w, s, registry, 1);
    const auto high = DownHit(w, 150.5f, 10.5f);
    CHECK(w.StaticPieces() == 6 && high && Near(*high, *low + 4.f, 0.015f));
    // 部品を切ると当たりも消える。
    s.Find(terrainId)->data.active = false;
    Run(w, s, registry, 1);
    CHECK(w.StaticPieces() == 0 && !DownHit(w, 150.5f, 10.5f));
    Terrains().Clear();
}

// 大きな地形 (区画が kNowChunks より多い) の当たりは少しずつ (docs/TERRAIN.md 12 章): 動く物のまわりの区画はその刻みで作り、
// ほかは物理が裏で作って後から足す。変えた区画も、急がない所は作り直すまで前の当たりのまま。変わった区画だけを物理に渡す。
RM_TEST(TerrainPhysics_BigTerrainBuildsNearMoversNowAndTheRestLater) {
    Terrains().Clear();
    TerrainData t = MakeTerrain({1.f, 9, 9, -50.f, 150.f}, [](int px, int pz) { return 0.01f * static_cast<float>(px + pz); });
    const size_t count = t.chunks.size();
    CHECK(count > terrain_x_physics::kNowChunks);
    Scene s = NewScene();
    const int terrainId = PlaceTerrain(s, t, "b16b16b16b16b16b16b16b16b16b16b1", {0, 0, 0});
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero).position = {8.5f * 64.f, 20.f, 8.5f * 64.f};  // (区画 (8, 8) の真ん中)
    Add<physics::Character>(s, hero);
    RuntimeRegistry registry;
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld w;
    Run(w, s, registry, 1);
    // その刻み: 足元の区画はある (キャラクターが落ちない)。全部ではない。
    CHECK(DownHit(w, 8.5f * 64.f + 3.f, 8.5f * 64.f).has_value());
    CHECK(w.StaticPieces() < count);
    // 裏で残りを作って足す (待つ: 数秒まで)。
    const auto until = [&](const std::function<bool()>& done) {
        const auto t0 = std::chrono::steady_clock::now();
        while (!done() && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(20)) {
            Run(w, s, registry, 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return done();
    };
    CHECK(until([&] { return w.StaticPieces() == count; }));
    const auto low = DownHit(w, 10.5f, 10.5f);
    CHECK(low && Near(*low, *HeightAt(Stored("b16b16b16b16b16b16b16b16b16b16b1"), 10.5f, 10.5f), 0.015f));
    // 遠い区画 (0, 0) を上げる: 作り直すまで前の当たりのまま、やがて新しい高さ。区画の数は変わらない。
    game_x_terrain::StoredTerrain& stored = *Terrains().Loaded(AssetRef{"b16b16b16b16b16b16b16b16b16b16b1"});
    const auto raise = [&](int index) {
        auto raised = std::make_shared<TerrainChunk>(*stored.data.chunks[static_cast<size_t>(index)]);
        for (float& h : raised->heights) h += 4.f;
        raised->version = NextChunkVersion();
        stored.data.chunks[static_cast<size_t>(index)] = std::move(raised);
    };
    raise(0);
    Run(w, s, registry, 1);
    const auto mid = DownHit(w, 10.5f, 10.5f);
    CHECK(mid && (Near(*mid, *low, 0.015f) || Near(*mid, *low + 4.f, 0.015f)) && w.StaticPieces() == count);
    CHECK(until([&] {
        const auto h = DownHit(w, 10.5f, 10.5f);
        return h && Near(*h, *low + 4.f, 0.015f);
    }));
    // キャラクターの足元の区画を上げる: その刻みで新しい高さ。
    const auto under = DownHit(w, 8.5f * 64.f + 3.f, 8.5f * 64.f);
    raise(8 * 9 + 8);
    Run(w, s, registry, 1);
    const auto now = DownHit(w, 8.5f * 64.f + 3.f, 8.5f * 64.f);
    CHECK(under && now && Near(*now, *under + 4.f, 0.015f) && w.StaticPieces() == count);
    // 部品を切ると当たりも全部消える。
    s.Find(terrainId)->data.active = false;
    Run(w, s, registry, 1);
    CHECK(w.StaticPieces() == 0 && !DownHit(w, 10.5f, 10.5f));
    Terrains().Clear();
}

// 口 ground: 地形の三角形の高さと向き (エンティティの場所を足す)。穴・地形の外は無い。重なった地形は一番高い物。
// 答える者がいなければ地面なし。スクリプトの RMTerrain.h も同じ答え。
RM_TEST(TerrainGround_AnswersHeightNormalHolesAndOverlaps) {
    Terrains().Clear();
    Scene s = NewScene();
    RuntimeRegistry none;
    CHECK(!game_x_3d::HasGround(&none) && !game_x_3d::GroundAt(&none, s, nullptr, 0, 0));
    TerrainData t = MakeTerrain({2.f, 1, 1, -50.f, 150.f}, [](int px, int pz) { return 0.25f * static_cast<float>(px) + 0.1f * static_cast<float>(pz); });
    Punch(t, 30, 30, 31, 31);
    const Vec3 origin{10.f, 4.f, -20.f};
    PlaceTerrain(s, t, "11112222333344445555666677778888", origin);
    const TerrainData& d = Stored("11112222333344445555666677778888");
    RuntimeRegistry registry;
    game_x_terrain::RegisterRuntime(registry);
    CHECK(game_x_3d::HasGround(&registry));
    const auto g = game_x_3d::GroundAt(&registry, s, nullptr, origin.x + 33.3f, origin.z + 47.1f);
    CHECK(g && Near(g->height, origin.y + *HeightAt(d, 33.3f, 47.1f)) && Near(g->normal.y, NormalAt(d, 33.3f, 47.1f)->y) && g->normal.x < 0.f);
    CHECK(!game_x_3d::GroundAt(&registry, s, nullptr, origin.x + 61.f, origin.z + 61.f));  // (穴)
    CHECK(!game_x_3d::GroundAt(&registry, s, nullptr, origin.x - 1.f, origin.z + 10.f));   // (外)
    // 2 つ目の地形を 50 m 上に重ねる: 一番高い物。それを切ると元に戻る。
    TerrainData flat = MakeTerrain({2.f, 1, 1, -50.f, 150.f}, [](int, int) { return 0.f; });
    const int upper = PlaceTerrain(s, flat, "99998888777766665555444433332222", {origin.x + 20.f, origin.y + 50.f, origin.z});
    const auto over = game_x_3d::GroundAt(&registry, s, nullptr, origin.x + 33.3f, origin.z + 47.1f);
    CHECK(over && Near(over->height, origin.y + 50.f) && Near(over->normal.y, 1.f));
    s.Find(upper)->data.active = false;
    CHECK(Near(game_x_3d::GroundAt(&registry, s, nullptr, origin.x + 33.3f, origin.z + 47.1f)->height, g->height));
    // スクリプト: 同じ答え。地面の無い所は 0 を返して何も書かない。
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto* api = static_cast<const RmTerrainApi*>(game_x_terrain::ScriptTerrainPart().table);
    const float at[3] = {origin.x + 33.3f, 999.f, origin.z + 47.1f};
    float h = 0, n[3] = {0, 0, 0};
    CHECK(api->groundAt(&world, at, &h, n) == 1 && Near(h, g->height) && Near(n[1], g->normal.y));
    const float outside[3] = {origin.x - 5.f, 0.f, origin.z};
    h = -7.f;
    CHECK(api->groundAt(&world, outside, &h, nullptr) == 0 && h == -7.f);
    Terrains().Clear();
}

// 天候 × 気候: 地面に答える者がいるとき、濡れと積雪の地図のマスの気温をマスの地面の高さで聞く (山の上だけ雪)。地面の無いマスは
// 一番近い地面のあるマスの高さ (ROADMAP 5: カメラの高さは使わない)。答える者がいないときはカメラの高さ (前のまま)。
RM_TEST(TerrainGround_WeatherAsksTheGroundHeightForWetMapCells) {
    Terrains().Clear();
    Scene s = NewScene();
    s.SetSettingTypes({&reflect::TypeOf<climate::ClimateSettings>(), &reflect::TypeOf<weather::Weather>()});
    climate::ClimateSettings& c = *s.Setting<climate::ClimateSettings>();
    c.temperature = 6.f;  // 0 m で 6 ℃ (雨)、1500 m で -3 ℃ (雪)
    c.lapse = 0.6f;
    const TerrainData plateau = MakeTerrain({1.f, 1, 1, -50.f, 150.f}, [](int, int) { return 0.f; });
    PlaceTerrain(s, plateau, "abcdefabcdefabcdefabcdefabcdef12", {0.f, 1500.f, 0.f});  // (x, z: 0..64)
    const int cam = s.Create("カメラ");
    Add<space3d::Transform>(s, cam).position = {0.f, 0.f, 0.f};
    auto run = [&](const RuntimeRegistry& reg) {
        game_production::SystemContext ctx{s, 0.016f};
        ctx.camera = static_cast<uint64_t>(cam);
        ctx.registry = &reg;
        for (const auto& sys : reg.Contributions<game_production::SystemInfo>(game_production::kSystemPoint)) sys.item->run(ctx);
        const weather::Weather& w = *s.Setting<weather::Weather>();
        const auto cell = [&](float x, float z) {
            const int i = static_cast<int>(std::floor(x / weather::kWetMapCell)) - w.placeFirstX, j = static_cast<int>(std::floor(z / weather::kWetMapCell)) - w.placeFirstZ;
            return w.placeCells[static_cast<size_t>(j * weather::kWetMapCells + i)].snow;
        };
        return std::pair{cell(20.f, 20.f), cell(-20.f, -20.f)};  // (地形の上 / 地形の外)
    };
    RuntimeRegistry climateOnly;
    weather_x_climate::RegisterRuntime(climateOnly);
    const auto [overBefore, outsideBefore] = run(climateOnly);
    CHECK(overBefore == 0.f && outsideBefore == 0.f);  // (カメラの高さ 0 m: どこも雨)
    RuntimeRegistry both;
    weather_x_climate::RegisterRuntime(both);
    game_x_terrain::RegisterRuntime(both);
    const auto [over, outside] = run(both);
    CHECK(over == 1.f && outside == 1.f);  // (地形の上は 1500 m の気温で雪。外も一番近い地面 - 台地の縁 - の高さで雪)
    Terrains().Clear();
}

// FIX_LIST 1-b の 7: 濡れと積雪の地図のマスの地面の高さ (64 x 64 点) は、カメラが 1 マスをまたぐか、地面の答えの印 (GroundStamp) が
// 変わったときだけ聞き直す。印を出さない答える者には毎回聞く。地形を替える (読み直す・変える) と印が変わり、雪もすぐ付いてくる。
namespace {
int gGroundAsked = 0;
uint64_t gGroundStampValue = 1;
float gGroundHeight = 1500.f;
void CountingGround(const Scene&, const game_production::AssetAccess*, std::span<const Vec2> xz, std::span<std::optional<game_x_3d::GroundHere>> out) {
    ++gGroundAsked;
    for (size_t i = 0; i < xz.size() && i < out.size(); ++i) out[i] = game_x_3d::GroundHere{gGroundHeight, {0, 1, 0}};
}
uint64_t CountingStamp(const Scene&, const game_production::AssetAccess*) { return gGroundStampValue; }
}  // namespace

RM_TEST(TerrainGround_WeatherKeepsCellHeightsUntilTheCameraOrGroundChanges) {
    Terrains().Clear();
    Scene s = NewScene();
    s.SetSettingTypes({&reflect::TypeOf<climate::ClimateSettings>(), &reflect::TypeOf<weather::Weather>()});
    climate::ClimateSettings& c = *s.Setting<climate::ClimateSettings>();
    c.temperature = 6.f;  // 0 m で 6 ℃ (雨)、1500 m で -3 ℃ (雪)
    c.lapse = 0.6f;
    // 地図のマス (0, 0) の雪の割合 (カメラ `eye`)。
    const auto snowAt = [&](const RuntimeRegistry& reg, Vec3 eye) {
        weather::Weather ask;
        const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
        if (places.empty() || !places[0].item->cells) return -1.f;
        places[0].item->cells(ask, s, &reg, nullptr, eye, weather::kWetMapCell);
        const int i = -ask.placeFirstX, j = -ask.placeFirstZ;
        if (i < 0 || i >= weather::kWetMapCells || j < 0 || j >= weather::kWetMapCells) return -1.f;
        return ask.placeCells[static_cast<size_t>(j * weather::kWetMapCells + i)].snow;
    };
    static const game_x_3d::GroundInfo kStamped{&CountingGround, &CountingStamp};
    RuntimeRegistry stamped;
    weather_x_climate::RegisterRuntime(stamped);
    stamped.Contribute(game_x_3d::kGroundPoint, kStamped);
    gGroundAsked = 0;
    gGroundHeight = 1500.f;
    CHECK(snowAt(stamped, {0.5f, 0.f, 0.5f}) == 1.f && gGroundAsked == 1);
    CHECK(snowAt(stamped, {0.5f, 0.f, 0.5f}) == 1.f && gGroundAsked == 1);           // (同じ: 聞かない)
    CHECK(snowAt(stamped, {0.6f, 900.f, 0.7f}) == 1.f && gGroundAsked == 1);         // (同じマスの中で動いた・上下した: 聞かない)
    CHECK(snowAt(stamped, {0.5f + 3 * weather::kWetMapCell, 0.f, 0.5f}) == 1.f && gGroundAsked == 2);  // (マスをまたいだ)
    gGroundHeight = 0.f;
    ++gGroundStampValue;  // (地面が変わった: 印も変わる)
    CHECK(snowAt(stamped, {0.5f + 3 * weather::kWetMapCell, 0.f, 0.5f}) == 0.f && gGroundAsked == 3);
    static const game_x_3d::GroundInfo kPlain{&CountingGround};
    RuntimeRegistry plain;
    weather_x_climate::RegisterRuntime(plain);
    plain.Contribute(game_x_3d::kGroundPoint, kPlain);
    CHECK(!game_x_3d::GroundStamp(&plain, s, nullptr));
    gGroundAsked = 0;
    snowAt(plain, {0.5f, 0.f, 0.5f});
    snowAt(plain, {0.5f, 0.f, 0.5f});
    CHECK(gGroundAsked == 2);  // (印が無い: 毎回)
    // 地形: 置いた台地 (1500 m) の上は雪。同じ置き場の地形を低い物に替えると (読み直し・Undo と同じ Replace)、同じマスでも雨。
    RuntimeRegistry terrain;
    weather_x_climate::RegisterRuntime(terrain);
    game_x_terrain::RegisterRuntime(terrain);
    const TerrainData plateau = MakeTerrain({1.f, 1, 1, -50.f, 150.f}, [](int, int) { return 0.f; });
    PlaceTerrain(s, plateau, "abcdefabcdefabcdefabcdefabcdef13", {0.f, 1500.f, 0.f});
    const std::optional<uint64_t> before = game_x_3d::GroundStamp(&terrain, s, nullptr);
    CHECK(before && before == game_x_3d::GroundStamp(&terrain, s, nullptr));
    CHECK(snowAt(terrain, {20.5f, 0.f, 20.5f}) == 1.f);
    game_x_terrain::StoredTerrain* stored = Terrains().Loaded(AssetRef{"abcdefabcdefabcdefabcdefabcdef13"});
    CHECK(stored != nullptr);
    if (stored) {
        game_x_terrain::TerrainStore::Replace(*stored, MakeTerrain({1.f, 1, 1, -1600.f, 150.f}, [](int, int) { return -1500.f; }));
        CHECK(game_x_3d::GroundStamp(&terrain, s, nullptr) != before);
        CHECK(snowAt(terrain, {20.5f, 0.f, 20.5f}) == 0.f);  // (地面は 0 m: 6 ℃ で雨)
    }
    Terrains().Clear();
}

// 段階 7: エディターの「はじめから積もっている雪」の見本 (天候の口の cells) も、Play と同じくマスの地面の高さで聞く。気候のタブが
// 気温を地面の高さで見せるための口 rm_engine.climate.ground (気候 × 3D が答える): 地形の上は地面の高さ、外は答え無し。
RM_TEST(TerrainGround_EditorSnowPreviewAndClimateMapAskTheGround) {
    Terrains().Clear();
    Scene s = NewScene();
    s.SetSettingTypes({&reflect::TypeOf<climate::ClimateSettings>(), &reflect::TypeOf<weather::Weather>()});
    climate::ClimateSettings& c = *s.Setting<climate::ClimateSettings>();
    c.temperature = 6.f;
    c.lapse = 0.6f;
    const TerrainData plateau = MakeTerrain({1.f, 1, 1, -50.f, 150.f}, [](int, int) { return 0.f; });
    PlaceTerrain(s, plateau, "abcdefabcdefabcdefabcdefabcdef12", {0.f, 1500.f, 0.f});  // (x, z: 0..64)
    // 見本の地図 (1 マス kPreviewWetMapCell m) の、カメラ `eye` のときの (x, z) のマスの雪の割合。
    const auto preview = [&](const RuntimeRegistry& reg, Vec3 eye, float x, float z) {
        weather::Weather ask;
        const auto places = reg.Contributions<weather::WeatherPlaceInfo>(weather::kWeatherPlacePoint);
        CHECK(places.size() == 1 && places[0].item->cells);
        if (places.empty() || !places[0].item->cells) return -1.f;
        places[0].item->cells(ask, s, &reg, nullptr, eye, weather::kPreviewWetMapCell);
        const int i = static_cast<int>(std::floor(x / weather::kPreviewWetMapCell)) - ask.placeFirstX;
        const int j = static_cast<int>(std::floor(z / weather::kPreviewWetMapCell)) - ask.placeFirstZ;
        CHECK(i >= 0 && i < weather::kWetMapCells && j >= 0 && j < weather::kWetMapCells);
        if (i < 0 || i >= weather::kWetMapCells || j < 0 || j >= weather::kWetMapCells) return -1.f;
        return ask.placeCells[static_cast<size_t>(j * weather::kWetMapCells + i)].snow;
    };
    RuntimeRegistry climateOnly;
    weather_x_climate::RegisterRuntime(climateOnly);
    CHECK(preview(climateOnly, {0.f, 0.f, 0.f}, 20.f, 20.f) == 0.f && preview(climateOnly, {0.f, 0.f, 0.f}, -20.f, -20.f) == 0.f);  // (カメラは 0 m: 6 ℃)
    CHECK(preview(climateOnly, {0.f, 3000.f, 0.f}, -20.f, -20.f) == 1.f);  // (地面に答える者がいない: カメラの高さのまま)
    CHECK(!climate::HasClimateGround(&climateOnly));
    RuntimeRegistry all;
    weather_x_climate::RegisterRuntime(all);
    game_x_terrain::RegisterRuntime(all);
    // 地形の上は 1500 m の気温で雪。地形の外も一番近い地面 (台地の縁) の高さで雪。カメラの高さによらない (ROADMAP 5: 前は
    // 地形の外のマスがカメラの高さで、カメラを上げ下げすると雪が変わった)。
    for (const float y : {0.f, 3000.f, -3000.f}) {
        CHECK(preview(all, {0.f, y, 0.f}, 20.f, 20.f) == 1.f && preview(all, {0.f, y, 0.f}, -20.f, -20.f) == 1.f);
    }
    // 地図の中のどこにも地面が無い (地形から遠い): 気候の基準の高さ (0 m: 6 ℃ で雨)。カメラが 3000 m (-12 ℃) でも。
    CHECK(preview(all, {5000.f, 3000.f, 0.f}, 5000.f, 0.f) == 0.f);
    // 気候の地図の地面: 気候 × 3D が入ると、地形の上だけ答える (地形が無ければ答え無し)。
    CHECK(!climate::HasClimateGround(&all));
    climate_x_3d::RegisterRuntime(all);
    CHECK(climate::HasClimateGround(&all));
    const Vec2 xz[] = {{20.f, 20.f}, {-20.f, -20.f}};
    std::optional<float> heights[2] = {7.f, 7.f};
    climate::ClimateGroundAt(&all, s, nullptr, xz, heights);
    CHECK(heights[0] && Near(*heights[0], 1500.f, 0.01f) && !heights[1]);
    RuntimeRegistry noTerrain;
    climate_x_3d::RegisterRuntime(noTerrain);
    climate::ClimateGroundAt(&noTerrain, s, nullptr, xz, heights);
    CHECK(!heights[0] && !heights[1]);
    Terrains().Clear();
}

// 段階 4 (塗り分け): 物理のマスの材質 = そのマスの一番濃い層の場所 (光線の RayHit::material で当たった所の層が分かる)。塗って
// いない区画も 0 (光線は -1 にならない)。スクリプトの RMTerrain.h (版 2) の LayerAt / LayerWeight と、版 1 の表も渡すこと。
// 層の並びが変わると区画の形の版も変わる (マスの材質の場所が変わるので作り直す)。
RM_TEST(TerrainPhysics_CellMaterialIsTheDominantLayerAndScriptsReadLayers) {
    Terrains().Clear();
    TerrainData t = MakeTerrain({1.f, 3, 1, -50.f, 150.f}, [](int, int) { return 2.f; });
    CHECK(AddLayer(t, "草地") == 2 && AddLayer(t, "岩") == 3);
    BrushSettings b;
    b.soft = 0.f;
    b.strength = 1.f;
    b.radius = 6.f;
    b.layer = 2;
    ApplyStamp(t, BrushTool::Paint, b, false, {20.f, 20.f});
    b.layer = 3;
    b.radius = 5.f;
    ApplyStamp(t, BrushTool::Paint, b, false, {90.f, 30.f});
    const physics::StaticGeometry g0 = terrain_x_physics::ChunkGeometry(t, 0, 0);
    CHECK(g0.heightGrids.size() == 1 && g0.heightGrids[0].materials.size() == 64u * 64u && g0.heightGrids[0].materials[20 * 64 + 20] == 1 &&
          g0.heightGrids[0].materials[5 * 64 + 5] == 0);
    const physics::StaticGeometry g2 = terrain_x_physics::ChunkGeometry(t, 2, 0);
    const std::vector<uint8_t>& unpainted = g2.heightGrids[0].materials;  // (塗っていない: 全部 0)
    CHECK(unpainted.size() == 64u * 64u && std::all_of(unpainted.begin(), unpainted.end(), [](uint8_t m) { return m == 0; }));
    const Vec3 origin{-30.f, 1.f, 12.f};
    Scene s = NewScene();
    PlaceTerrain(s, t, "c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0c0", origin);
    RuntimeRegistry registry;
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld w;
    Run(w, s, registry, 1);
    const auto down = [&](float x, float z) { return w.Raycast({origin.x + x, 100.f, origin.z + z}, {0, -1, 0}, 300.f); };
    const auto grass = down(20.5f, 20.5f), rock = down(90.5f, 30.5f), soil = down(5.5f, 5.5f), plain = down(150.5f, 30.5f);
    CHECK(grass && rock && soil && plain);
    if (grass && rock && soil && plain) CHECK(grass->material == 1 && rock->material == 2 && soil->material == 0 && plain->material == 0);
    // スクリプト: 一番濃い層の名前と、層の濃さ。地面の無い所は -1 / 0。
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto* api = static_cast<const RmTerrainApi*>(game_x_terrain::ScriptTerrainPart().table);
    CHECK(game_x_terrain::ScriptTerrainPart().version == 4u && game_x_terrain::ScriptTerrainPartVersion1().version == 1u &&
          game_x_terrain::ScriptTerrainPartVersion1().table == api && game_x_terrain::ScriptTerrainPartVersion2().version == 2u &&
          game_x_terrain::ScriptTerrainPartVersion2().table == api && game_x_terrain::ScriptTerrainPartVersion3().version == 3u &&
          game_x_terrain::ScriptTerrainPartVersion3().table == api);
    // 草を描く距離 (版 4): 負は読むだけ。地形の無いシーンは -1。
    CHECK(Near(api->grassDistance(&world, -1.f), 80.f) && Near(api->grassDistance(&world, 350.f), 350.f) && Near(api->grassDistance(&world, std::nanf("")), 350.f) &&
          api->grassDistance(&world, 0.f) == 0.f);
    Scene bare = NewScene();
    game_production::ScriptWorld nowhere;
    nowhere.scene = &bare;
    CHECK(api->grassDistance(&nowhere, 50.f) == -1.f);
    char name[64] = {};
    const float at[3] = {origin.x + 20.f, 0.f, origin.z + 20.f};
    CHECK(api->layerAt(&world, at, name, sizeof(name)) == static_cast<int>(std::string("草地").size()) && std::string(name) == "草地");
    CHECK(Near(api->layerWeight(&world, at, "草地"), 1.f) && api->layerWeight(&world, at, "岩") == 0.f && api->layerWeight(&world, at, "無い") == 0.f);
    char tiny[3] = {'x', 'x', 'x'};
    CHECK(api->layerAt(&world, at, tiny, sizeof(tiny)) == static_cast<int>(std::string("草地").size()) && tiny[2] == '\0');  // (切って 0 で終える)
    const float soilAt[3] = {origin.x + 5.f, 0.f, origin.z + 5.f};
    CHECK(api->layerAt(&world, soilAt, name, sizeof(name)) >= 0 && std::string(name) == "土");
    const float outside[3] = {origin.x - 5.f, 0.f, origin.z};
    name[0] = 'q';
    CHECK(api->layerAt(&world, outside, name, sizeof(name)) == -1 && name[0] == 'q' && api->layerWeight(&world, outside, "土") == 0.f);
    // 層の並びが変わると形の版が変わる。
    const uint64_t version = terrain_x_physics::ChunkGridVersion(t, 2, 0);
    TerrainData fewer = t;
    CHECK(RemoveLayer(fewer, 2) && terrain_x_physics::ChunkGridVersion(fewer, 2, 0) != version);
    Terrains().Clear();
}

// 光線の当たりの地面の種類 (材質の名前 = 層の名前): 物理の Raycast / SphereCast と、スクリプトの物理の版 7 (raycastMaterial: 番号・
// 名前・短い入れ物で切る・自分を除く)。部品のコライダーの箱は -1 と空。版 1〜6 の表もそのまま出ている (古いスクリプト)。層の名前を
// 変えると区画の形の版が変わる (名前も作り直す)。
RM_TEST(TerrainPhysics_RayHitTellsTheGroundKind) {
    Terrains().Clear();
    TerrainData t = MakeTerrain({1.f, 2, 1, -50.f, 150.f}, [](int, int) { return 2.f; });
    CHECK(AddLayer(t, "草地") == 2);
    BrushSettings b;
    b.soft = 0.f;
    b.strength = 1.f;
    b.radius = 6.f;
    b.layer = 2;
    ApplyStamp(t, BrushTool::Paint, b, false, {20.f, 20.f});
    const physics::StaticGeometry g0 = terrain_x_physics::ChunkGeometry(t, 0, 0);
    CHECK(g0.materialNames.size() == 2 && g0.materialNames[0] == "土" && g0.materialNames[1] == "草地");
    const Vec3 origin{-30.f, 1.f, 12.f};
    Scene s = NewScene();
    PlaceTerrain(s, t, "d1d1d1d1d1d1d1d1d1d1d1d1d1d1d1d1", origin);
    const int box = s.Create("箱");
    Add<space3d::Transform>(s, box).position = {origin.x + 100.f, origin.y + 10.f, origin.z + 30.f};
    Add<physics::Collider>(s, box).size = {2.f, 2.f, 2.f};
    RuntimeRegistry registry;
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld& w = physics::WorldOf(s);
    Run(w, s, registry, 1);
    const auto down = [&](float x, float z) { return w.Raycast({origin.x + x, 100.f, origin.z + z}, {0, -1, 0}, 300.f); };
    const auto grass = down(20.5f, 20.5f), soil = down(5.5f, 5.5f), onBox = down(100.f, 30.f);
    CHECK(grass && soil && onBox && onBox->entity == box);
    if (grass && soil && onBox) {
        CHECK(grass->material == 1 && grass->materialName == "草地" && soil->material == 0 && soil->materialName == "土");
        CHECK(onBox->material == -1 && onBox->materialName.empty());
    }
    const auto ball = w.SphereCast({origin.x + 20.5f, 50.f, origin.z + 20.5f}, {0, -1, 0}, 0.3f, 100.f);
    CHECK(ball && ball->materialName == "草地");
    // スクリプト (版 8)。
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto& part = physics::ScriptPhysicsPart8();
    CHECK(std::string(part.name) == RM_PART_PHYSICS && part.version == RM_PART_PHYSICS_VERSION8 && physics::ScriptPhysicsPart7().version == 7u);
    const auto* api = static_cast<const RmPhysicsApi8*>(part.table);
    const float from[3] = {origin.x + 20.5f, 100.f, origin.z + 20.5f}, dir[3] = {0, -1, 0};
    RmRayHit hit{};
    int32_t material = -7;
    char name[64] = {};
    uint32_t length = 0;
    CHECK(api->raycastMaterial(&world, from, dir, 300.f, 0, &hit, &material, name, sizeof(name), &length) == 1);
    CHECK(material == 1 && std::string(name) == "草地" && length == std::string("草地").size() && Near(hit.point[1], origin.y + 2.f, 0.05f));
    char tiny[4] = {'x', 'x', 'x', 'x'};
    CHECK(api->raycastMaterial(&world, from, dir, 300.f, 0, &hit, &material, tiny, sizeof(tiny), &length) == 1 && tiny[3] == '\0' &&
          length == std::string("草地").size());  // (切って 0 で終える。長さは全部)
    const float overBox[3] = {origin.x + 100.f, 100.f, origin.z + 30.f};
    CHECK(api->raycastMaterial(&world, overBox, dir, 300.f, 0, &hit, &material, name, sizeof(name), &length) == 1);
    CHECK(hit.entity == static_cast<uint64_t>(box) && material == -1 && name[0] == '\0' && length == 0);
    CHECK(api->raycastMaterial(&world, overBox, dir, 300.f, static_cast<uint64_t>(box), &hit, &material, name, sizeof(name), &length) == 1 &&
          hit.entity != static_cast<uint64_t>(box) && material == 0 && std::string(name) == "土");  // (箱を除く: 下の地面)
    const float up[3] = {0, 1, 0};
    material = 5;
    CHECK(api->raycastMaterial(&world, from, up, 300.f, 0, &hit, &material, name, sizeof(name), &length) == 0 && material == 5);
    // 層の名前を変えると形の版が変わる。
    const uint64_t version = terrain_x_physics::ChunkGridVersion(t, 0, 0);
    TerrainData renamed = t;
    renamed.layers[1].name = "芝";
    CHECK(terrain_x_physics::ChunkGridVersion(renamed, 0, 0) != version);
    Terrains().Clear();
}

// スクリプトが地形を変える (段階 10。RMTerrain.h の版 3): 筆と同じ式で下げる・上げる・平らに・穴を開けて埋める。物理の当たりも
// 次のステップで変わる。地形の外・知らない道具は何もしない。Play のサービスが消える (Play を止める) と元の地形に戻る。
RM_TEST(TerrainScript_ShapesTheGroundOnlyWhilePlaying) {
    Terrains().Clear();
    const std::string guid = "77776666555544443333222211110000";
    const TerrainData t = MakeTerrain({1.f, 2, 2, -50.f, 150.f}, [](int, int) { return 5.f; });
    const Vec3 origin{-10.f, 2.f, 3.f};
    Scene s = NewScene();
    PlaceTerrain(s, t, guid, origin);
    RuntimeRegistry registry;
    game_x_terrain::RegisterRuntime(registry);
    terrain_x_physics::RegisterRuntime(registry);
    physics::PhysicsWorld w;
    Run(w, s, registry, 1);
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto* api = static_cast<const RmTerrainApi*>(game_x_terrain::ScriptTerrainPart().table);
    const float center[3] = {origin.x + 64.f, 0.f, origin.z + 64.f};  // (4 つの区画の角)
    const uint64_t first = Stored(guid).Chunk(0, 0).version;
    CHECK(api->shape(&world, 1, center, 6.f, 2.5f, 0.f) == 1);  // 下げる: 真ん中だけ 2.5 m。縁の外はそのまま
    CHECK(Near(*HeightAt(Stored(guid), 64.f, 64.f), 2.5f, 0.01f) && Near(*HeightAt(Stored(guid), 64.f, 75.f), 5.f) && Stored(guid).Chunk(0, 0).version != first);
    Run(w, s, registry, 1);
    const auto dug = DownHit(w, center[0], center[2]);
    CHECK(dug && Near(*dug, origin.y + 2.5f, 0.02f));
    CHECK(api->shape(&world, 0, center, 6.f, 1.f, 0.f) == 1 && Near(*HeightAt(Stored(guid), 64.f, 64.f), 3.5f, 0.01f));  // 上げる
    CHECK(api->shape(&world, 3, center, 6.f, 1.f, origin.y + 10.f) == 1 && Near(*HeightAt(Stored(guid), 64.f, 64.f), 10.f, 0.01f));  // 平らに
    CHECK(api->shape(&world, 4, center, 4.f, 1.f, 0.f) == 1 && !HeightAt(Stored(guid), 64.f, 64.f));  // 穴
    CHECK(api->shape(&world, 4, center, 4.f, 1.f, 0.f) == 0);  // (もう穴: 何も変わらない)
    CHECK(api->shape(&world, 5, center, 4.f, 1.f, 0.f) == 1 && HeightAt(Stored(guid), 64.f, 64.f));  // 埋める
    const float outside[3] = {origin.x - 50.f, 0.f, origin.z};
    CHECK(api->shape(&world, 1, outside, 6.f, 1.f, 0.f) == 0 && api->shape(&world, 9, center, 6.f, 1.f, 0.f) == 0);
    CHECK(Terrains().Loaded(AssetRef{guid})->beforePlay.has_value());
    // Play を止める (サービスが消える): 元の地形に。当たりも戻る。
    { auto service = game_x_terrain::CreatePlayTerrainEdits({}); }
    CHECK(Near(*HeightAt(Stored(guid), 64.f, 64.f), 5.f) && !Terrains().Loaded(AssetRef{guid})->beforePlay);
    Run(w, s, registry, 1);
    const auto back = DownHit(w, center[0], center[2]);
    CHECK(back && Near(*back, origin.y + 5.f, 0.02f));
    Terrains().Clear();
}
