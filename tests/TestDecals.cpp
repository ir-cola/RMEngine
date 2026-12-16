// プラグイン デカール (plugins/rm_engine/decals) のテスト: 箱で三角形を切り出す (DecalCut.h)・スクリプトで貼る弾の跡の
// 数と時間 (DecalStamps.h)・スクリプトの表 (ScriptDecals.h)。描くところ (DecalMeshes.cpp) は GPU が要るので画面で見る。

#include "Test.h"

#include "rm_engine/decals/runtime/Decal.h"
#include "rm_engine/decals/runtime/DecalCut.h"
#include "rm_engine/decals/runtime/DecalStamps.h"
#include "rm_engine/decals/runtime/ScriptDecals.h"
#include "rm_engine/decals/runtime/sdk/RMDecalsAbi.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::decals;
using space3d::Mat4;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

Mat4 Place(Vec3 position, Vec3 rotation = {0, 0, 0}, Vec3 scale = {1, 1, 1}) {
    space3d::Transform t;
    t.position = position, t.rotation = rotation, t.scale = scale;
    return space3d::LocalMatrix(t);
}

// 2 x 2 の床 (y = 0)。表は上 (Cross(b - a, c - a) が +Y)。`flip`: 裏返し (表が下)。
struct Quad {
    std::vector<Vec3> positions{{-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}};
    std::vector<Vec3> normals{{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}};
    std::vector<uint32_t> indices{0, 2, 1, 0, 3, 2};
    explicit Quad(bool flip = false) {
        if (flip) indices = {0, 1, 2, 0, 2, 3};
    }
};

size_t Cut(const DecalBox& box, const Quad& q, const Mat4& world, DecalPiece& out) {
    const auto prepared = Prepare(box);
    if (!prepared) return 0;
    return CutMesh(*prepared, q.positions, q.normals, q.indices, world, {-1, 0, -1}, {1, 0, 1}, out);
}

// 切り出した三角形の面積の合計 (ワールド)。
float Area(const DecalPiece& p) {
    float area = 0;
    for (const auto& band : p.bands) {
        for (size_t i = 0; i + 2 < band.size(); i += 3) {
            const Vec3 a = p.vertices[band[i]].position, b = p.vertices[band[i + 1]].position, c = p.vertices[band[i + 2]].position;
            const Vec3 ab{b.x - a.x, b.y - a.y, b.z - a.z}, ac{c.x - a.x, c.y - a.y, c.z - a.z};
            area += 0.5f * space3d::Length(space3d::Cross(ab, ac));
        }
    }
    return area;
}

}  // namespace

RM_TEST(Decals_BandsFadeWithAngle) {
    const float cs = std::cos(60.f * 3.14159265f / 180.f), ce = std::cos(80.f * 3.14159265f / 180.f);
    CHECK(BandOf(1.f, cs, ce) == kFadeBands - 1);        // 真上: 一番濃い
    CHECK(BandOf(cs + 0.01f, cs, ce) == kFadeBands - 1);  // 薄くなり始める前
    const auto mid = BandOf((cs + ce) * 0.5f, cs, ce);    // 間: 途中の段
    CHECK(mid && *mid > 0 && *mid < kFadeBands - 1);
    CHECK(!BandOf(ce - 0.01f, cs, ce));  // 消える角度より横
    CHECK(!BandOf(0.f, cs, ce));         // 真横
    CHECK(!BandOf(-1.f, cs, ce));        // 裏
    CHECK(BandOf(0.6f, 0.5f, 0.5f) == kFadeBands - 1);  // 始めと終わりが同じ: 段を作らない (濃いか、貼らないか)
    CHECK(!BandOf(0.4f, 0.5f, 0.5f));
    CHECK(Near(BandAlpha(kFadeBands - 1), 1.f));
    CHECK(BandAlpha(0) > 0 && BandAlpha(0) < BandAlpha(1));
}

RM_TEST(Decals_CutsFloorInsideTheBox) {
    DecalBox box;
    box.world = Place({0, 0, 0});  // 1 x 1 x 1
    box.lift = 0.01f;
    DecalPiece piece;
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}), piece) == 2);
    CHECK(Near(Area(piece), 1.f, 1e-3f));  // 2 x 2 の床の真ん中 1 x 1 だけ
    CHECK(piece.bands[kFadeBands - 1].size() == piece.Triangles() * 3);  // 上向き: 全部一番濃い段
    for (const auto& v : piece.vertices) {
        CHECK(Near(v.position.y, 0.01f));  // 面の向きへ浮かせる
        CHECK(v.position.x >= -0.5001f && v.position.x <= 0.5001f && v.position.z >= -0.5001f && v.position.z <= 0.5001f);
        CHECK(Near(v.uv.x, v.position.x + 0.5f) && Near(v.uv.y, 0.5f - v.position.z));  // 絵の上は箱の +Z
        CHECK(Near(v.normal.y, 1.f));
    }
}

RM_TEST(Decals_SkipsBackFacesWallsAndFarMeshes) {
    DecalBox box;
    box.world = Place({0, 0, 0});
    DecalPiece piece;
    CHECK(Cut(box, Quad{true}, Place({0, 0, 0}), piece) == 0);              // 裏 (天井の上から)
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}, {90, 0, 0}), piece) == 0);      // 壁 (90 度)
    CHECK(Cut(box, Quad{}, Place({5, 0, 0}), piece) == 0);                  // 箱の外
    CHECK(Cut(box, Quad{}, Place({0, 0.6f, 0}), piece) == 0);               // 箱の上
    CHECK(piece.Empty());
    box.world = Place({0, 0, 0}, {0, 0, 0}, {0, 0, 0});  // 平らな箱
    CHECK(!Prepare(box));
}

RM_TEST(Decals_SlopeGetsFainterBand) {
    DecalBox box;
    box.world = Place({0, 0, 0}, {0, 0, 0}, {3, 3, 3});
    DecalPiece steep, gentle;
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}, {70, 0, 0}), steep) == 2);  // 70 度: 60 と 80 の間
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}, {30, 0, 0}), gentle) == 2);
    CHECK(steep.bands[kFadeBands - 1].empty());
    CHECK(gentle.bands[kFadeBands - 1].size() == 6);
    box.fadeStart = box.fadeEnd = 80;  // 段を作らない
    DecalPiece sharp;
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}, {70, 0, 0}), sharp) == 2 && sharp.bands[kFadeBands - 1].size() == 6);
}

RM_TEST(Decals_TurnedBoxProjectsAlongItsUp) {
    // 箱を X で 90 度倒す: 上が -Z か +Z を向く。床 (上向き) は真横になるので貼らず、Z を向いた壁には貼る。
    DecalBox box;
    box.world = Place({0, 0, 0}, {90, 0, 0});
    const auto prepared = Prepare(box);
    CHECK(prepared && Near(std::fabs(prepared->up.z), 1.f));
    DecalPiece piece;
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}), piece) == 0);
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}, {90, 0, 0}), piece) == 2);
    CHECK(Near(Area(piece), 1.f, 1e-3f));
}

RM_TEST(Decals_MirroredMeshStillFacesUp) {
    DecalBox box;
    box.world = Place({0, 0, 0});
    DecalPiece piece;
    CHECK(Cut(box, Quad{}, Place({0, 0, 0}, {0, 0, 0}, {-1, 1, 1}), piece) == 2);  // 左右を鏡にしても表は上のまま
    for (const auto& v : piece.vertices) CHECK(v.position.y > 0);
}

RM_TEST(Decals_CutsGroundGrid) {
    DecalBox box;
    box.world = Place({0, 0, 0}, {0, 0, 0}, {2, 2, 2});
    box.lift = 0;
    const auto prepared = Prepare(box);
    CHECK(prepared);
    const GroundGrid grid = GroundGridOf(*prepared, 0.5f, 48);
    CHECK(grid.cells == 4);
    CHECK(GroundGridOf(*prepared, 0.001f, 6).cells == 6);  // 多くても maxCells
    const size_t n = static_cast<size_t>(grid.cells + 1) * (grid.cells + 1);
    std::vector<float> heights(n, 0.f);
    std::vector<Vec3> normals(n, Vec3{0, 1, 0});
    std::vector<uint8_t> has(n, 1);
    DecalPiece piece;
    CHECK(CutGround(*prepared, grid, heights, normals, has, piece) == 32);  // 4 x 4 マス x 2
    CHECK(Near(Area(piece), 4.f, 1e-3f));
    // 表が上: 三角形の向き (Cross) が上を向く。
    const auto& tri = piece.bands[kFadeBands - 1];
    const Vec3 a = piece.vertices[tri[0]].position, b = piece.vertices[tri[1]].position, c = piece.vertices[tri[2]].position;
    CHECK(space3d::Cross({b.x - a.x, b.y - a.y, b.z - a.z}, {c.x - a.x, c.y - a.y, c.z - a.z}).y > 0);
    // 角の 1 つが無い: そこに触れる 1 マスだけ使わない。
    has[0] = 0;
    DecalPiece hole;
    CHECK(CutGround(*prepared, grid, heights, normals, has, hole) == 30);
    // 数が合わない: 何もしない。
    heights.pop_back();
    CHECK(CutGround(*prepared, grid, heights, normals, has, hole) == 0);
}

RM_TEST(Decals_ToMeshDataGoesToTargetSpace) {
    DecalBox box;
    box.world = Place({0, 0, 0});
    box.fadeStart = 10, box.fadeEnd = 80;
    DecalPiece piece;
    Cut(box, Quad{}, Place({0, 0, 0}), piece);
    Cut(box, Quad{}, Place({0, 0, 0}, {45, 0, 0}), piece);  // 別の段
    const space3d::MeshData world = ToMeshData(piece, nullptr);
    CHECK(world.parts.size() == 2);
    CHECK(world.parts[0].material < world.parts[1].material && world.parts[1].material == static_cast<int>(kFadeBands - 1));
    CHECK(world.indices.size() == piece.Triangles() * 3);
    const Mat4 target = Place({3, 0, 0});
    const auto back = space3d::Inverse(target);
    CHECK(back);
    const space3d::MeshData local = ToMeshData(piece, &*back);
    CHECK(local.vertices.size() == world.vertices.size());
    CHECK(Near(local.vertices[0].position.x, world.vertices[0].position.x - 3.f));
    CHECK(Near(local.min.x, world.min.x - 3.f) && Near(local.max.x, world.max.x - 3.f));
}

RM_TEST(Decals_StampMatrixFacesTheHit) {
    // 壁 (-Z を向く) に当たった: 箱の上 = 面の向き、絵の上 = 世界の上。
    const Mat4 wall = StampMatrix({1, 2, 3}, {0, 0, -2}, 0, {0.5f, 0.2f, 0.5f});
    const Vec3 up = space3d::TransformDirection(wall, {0, 1, 0});
    const Vec3 top = space3d::TransformDirection(wall, {0, 0, 1});
    CHECK(Near(up.z, -0.2f) && Near(up.y, 0));
    CHECK(Near(top.y, 0.5f));
    const Vec3 at = space3d::TransformPoint(wall, {0, 0, 0});
    CHECK(Near(at.x, 1) && Near(at.y, 2) && Near(at.z, 3));
    // 床: 絵の上は世界の奥。90 度回すと絵の上が横へ。
    const Mat4 floor = StampMatrix({0, 0, 0}, {0, 1, 0}, 0, {1, 1, 1});
    CHECK(Near(space3d::TransformDirection(floor, {0, 0, 1}).z, 1));
    const Mat4 turned = StampMatrix({0, 0, 0}, {0, 1, 0}, 90, {1, 1, 1});
    CHECK(Near(std::fabs(space3d::TransformDirection(turned, {0, 0, 1}).x), 1));
    // 向きが 0: 上向きにする。鏡にならない (行列式が正)。
    const Mat4 zero = StampMatrix({0, 0, 0}, {0, 0, 0}, 0, {1, 1, 1});
    CHECK(Near(space3d::TransformDirection(zero, {0, 1, 0}).y, 1));
    const Vec3 x{wall.m[0][0], wall.m[0][1], wall.m[0][2]}, y{wall.m[1][0], wall.m[1][1], wall.m[1][2]}, z{wall.m[2][0], wall.m[2][1], wall.m[2][2]};
    CHECK(space3d::Dot(space3d::Cross(x, y), z) > 0);
    // 弾の跡は当たった壁に貼れる: 壁の表 (-Z) が箱の上と同じ向き。
    DecalBox box;
    box.world = wall;
    DecalPiece piece;
    CHECK(Cut(box, Quad{}, Place({1, 2, 3}, {-90, 0, 0}), piece) == 2);
}

RM_TEST(Decals_StampsKeepNewestAndAge) {
    DecalStamps s;
    for (int i = 0; i < 5; ++i) AddStamp(s, Mat4{}, 3);
    CHECK(s.list.size() == 3);
    CHECK(s.list.front().serial == 3 && s.list.back().serial == 5);  // 古い物から消える
    CHECK(AddStamp(s, Mat4{}, 0) == 6 && s.list.size() == 1);        // 0 は 1 にそろえる
    AgeStamps(s, 1.f, 0.f);                                          // 消えるまでの秒が 0: 消えない
    CHECK(s.list.size() == 1 && Near(s.list.front().age, 1.f));
    AddStamp(s, Mat4{}, 10);
    AgeStamps(s, 1.5f, 2.f);  // 2.5 秒の物は消え、1.5 秒の物は残る
    CHECK(s.list.size() == 1 && s.list.front().serial == 7);
    CHECK(Near(StampAlpha(5, 0, 1), 1));
    CHECK(Near(StampAlpha(1, 10, 2), 1));
    CHECK(Near(StampAlpha(9, 10, 2), 0.5f));
    CHECK(Near(StampAlpha(10, 10, 2), 0));
    CHECK(Near(StampAlpha(3, 10, 0), 1));  // 消えていく秒が 0: 最後まで濃いまま
}

RM_TEST(Decals_ScriptTableStampsOnLook) {
    game_production::Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Decal>()});
    const int look = s.Create("弾の跡");
    s.AddComponent(look, reflect::TypeOf<Decal>());
    auto& d = *static_cast<Decal*>(s.Find(look)->FindComponent(reflect::TypeOf<Decal>().name)->value.Get());
    d.keep = 2;
    d.size = {0.2f, 0.1f, 0.2f};
    const int plain = s.Create("ただの物");
    game_production::ScriptWorld w;
    w.scene = &s;
    const auto& part = ScriptDecalsPart();
    CHECK(std::string(part.name) == RM_PART_DECALS && part.version == RM_PART_DECALS_VERSION);
    const auto* t = static_cast<const RmDecalsApi*>(part.table);
    const float at[3] = {0, 0, 0}, normal[3] = {0, 1, 0};
    CHECK(t->stamp(&w, static_cast<uint64_t>(look), at, normal, 0, 2) == 1);
    CHECK(t->stamp(&w, static_cast<uint64_t>(look), at, normal, 0, 1) == 1);
    CHECK(t->stamp(&w, static_cast<uint64_t>(look), at, normal, 0, 1) == 1);
    CHECK(t->count(&w, static_cast<uint64_t>(look)) == 2);  // 残す数まで
    CHECK(d.stamps && Near(space3d::TransformDirection(d.stamps->list.back().box, {1, 0, 0}).x, 0.2f));
    CHECK(t->stamp(&w, static_cast<uint64_t>(plain), at, normal, 0, 1) == 0);  // デカールの無い物
    CHECK(t->stamp(&w, 999999, at, normal, 0, 1) == 0);                        // 無い物
    const float bad[3] = {NAN, 0, 0};
    CHECK(t->stamp(&w, static_cast<uint64_t>(look), bad, normal, 0, 1) == 0);
    t->clear(&w, static_cast<uint64_t>(look));
    CHECK(t->count(&w, static_cast<uint64_t>(look)) == 0);
}
