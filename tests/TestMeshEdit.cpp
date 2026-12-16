// プラグイン 形の加工 (plugins/rm_engine/mesh_edit) のテスト: 形を刃で斬る (Slice.h) と、穴のある多角形の三角形分割
// (Polygon.h)。箱を真ん中で斬ると両方が閉じた形・体積の合計が元と同じ・ふたが外を向く・UV が切り口で続く・くの字と波・
// 何度斬っても壊れない・閉じていない形でも落ちない (docs/SLICE.md 3 章のテスト)。

#include "Test.h"

#include "core/asset/ImportSettings.h"
#include "rm_engine/mesh_edit/runtime/GlbWrite.h"
#include "rm_engine/mesh_edit/runtime/Polygon.h"
#include "rm_engine/mesh_edit/runtime/Slice.h"
#include "rm_engine/space3d/runtime/MeshFile.h"
#include "rm_engine/space3d/runtime/Primitives.h"

#include <cmath>
#include <vector>

using namespace rm;
using namespace rm::mesh_edit;
using space3d::MeshData;
using space3d::Shape;
using space3d::ShapeMesh;

namespace {

bool Near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

Blade Flat(Vec3 origin, Vec3 normal) {
    Blade b;
    b.origin = origin;
    b.normal = normal;
    // 表の向きに直交する線の向き
    b.across = std::fabs(normal.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    return b;
}

// ふたのパーツ (マテリアル capMaterial) の三角形の法線の和 (面積つき)。
Vec3 CapNormal(const MeshData& m, int capMaterial) {
    Vec3 sum{0, 0, 0};
    for (const space3d::MeshPart& p : m.parts) {
        if (p.material != capMaterial) continue;
        for (uint32_t i = p.firstIndex; i + 2 < p.firstIndex + p.indexCount; i += 3) {
            const Vec3 a = m.vertices[m.indices[i]].position, b = m.vertices[m.indices[i + 1]].position, c = m.vertices[m.indices[i + 2]].position;
            const Vec3 e1{b.x - a.x, b.y - a.y, b.z - a.z}, e2{c.x - a.x, c.y - a.y, c.z - a.z};
            sum = {sum.x + (e1.y * e2.z - e1.z * e2.y) * 0.5f, sum.y + (e1.z * e2.x - e1.x * e2.z) * 0.5f, sum.z + (e1.x * e2.y - e1.y * e2.x) * 0.5f};
        }
    }
    return sum;
}

}  // namespace

RM_TEST(MeshEdit_BoxCutInTwoIsClosedAndKeepsVolume) {
    const MeshData box = ShapeMesh(Shape::Box);
    CHECK(Closed(box));
    CHECK(Near(Volume(box), 1.f, 1e-4f));
    const SliceResult r = Slice(box, Flat({0, 0.1f, 0}, {0, 1, 0}));
    CHECK(r.cut);
    CHECK(r.capped);
    CHECK(r.problem.empty());
    CHECK(Closed(r.front));
    CHECK(Closed(r.back));
    CHECK(Near(Volume(r.front), 0.4f, 1e-3f));  // 上 (表) は y 0.1 .. 0.5
    CHECK(Near(Volume(r.back), 0.6f, 1e-3f));
    CHECK(Near(r.front.max.y, 0.5f, 1e-4f) && Near(r.front.min.y, 0.1f, 1e-4f));
    CHECK(Near(r.back.max.y, 0.1f, 1e-4f) && Near(r.back.min.y, -0.5f, 1e-4f));
    // ふた: 箱は 0 番を使う (マテリアルは持たない) -> ふたは 1 番。表のふたは下 (裏) を、裏のふたは上を向く。
    CHECK(r.capMaterial == 1);
    CHECK(r.front.materials.size() == 2 && r.front.materials[1].name == "切り口");
    const Vec3 nf = CapNormal(r.front, 1), nb = CapNormal(r.back, 1);
    CHECK(Near(nf.y, -1.f, 1e-3f) && Near(nf.x, 0, 1e-4f) && Near(nf.z, 0, 1e-4f));
    CHECK(Near(nb.y, 1.f, 1e-3f));
    for (const auto& v : r.front.vertices) CHECK(std::isfinite(v.normal.x) && std::isfinite(v.uv.x));
}

RM_TEST(MeshEdit_UvContinuesAcrossTheCut) {
    // 箱の横の面は UV が 0..1。真ん中 (y = 0) で斬った新しい頂点は、横の面では v = 0.5 (上下の間)。
    const SliceResult r = Slice(ShapeMesh(Shape::Box), Flat({0, 0, 0}, {0, 1, 0}));
    CHECK(r.cut);
    int onCut = 0;
    for (const space3d::MeshPart& p : r.back.parts) {
        if (p.material == r.capMaterial) continue;
        for (uint32_t i = p.firstIndex; i < p.firstIndex + p.indexCount; ++i) {
            const auto& v = r.back.vertices[r.back.indices[i]];
            if (std::fabs(v.position.y) < 1e-5f && std::fabs(v.normal.y) < 0.5f) {  // 横の面の、切り口の頂点
                ++onCut;
                CHECK(Near(v.uv.y, 0.5f, 1e-4f) || Near(v.uv.x, 0.5f, 1e-4f));
            }
        }
    }
    CHECK(onCut > 0);
}

RM_TEST(MeshEdit_TiltedCutsKeepVolumeOfBoxAndSphere) {
    for (const Shape s : {Shape::Box, Shape::Sphere, Shape::Cylinder, Shape::Capsule, Shape::Cone}) {
        const MeshData m = ShapeMesh(s);
        const float whole = Volume(m);
        const SliceResult r = Slice(m, Flat({0.05f, 0.02f, -0.03f}, {0.3f, 1.f, 0.2f}));
        CHECK(r.cut);
        CHECK(r.capped);
        CHECK(Closed(r.front) && Closed(r.back));
        CHECK(Volume(r.front) > 0 && Volume(r.back) > 0);
        CHECK(Near(Volume(r.front) + Volume(r.back), whole, whole * 2e-3f));
    }
}

RM_TEST(MeshEdit_BentAndWaveAndArcBlades) {
    const MeshData box = ShapeMesh(Shape::Box);
    for (const BladeShape shape : {BladeShape::Bent, BladeShape::Wave, BladeShape::Arc}) {
        BladeParams p;
        p.shape = shape;
        p.length = 1.f;
        p.height = 0.2f;
        p.bendAngle = 60;
        p.waves = 2;
        const std::vector<Vec2> line = BladeLine(p);
        CHECK(line.size() >= 3);
        for (size_t i = 1; i < line.size(); ++i) CHECK(line[i].x > line[i - 1].x);  // u が増える順
        Blade b = Flat({0, 0, 0}, {0, 1, 0});
        b.across = {1, 0, 0};
        b.line = line;
        const SliceResult r = Slice(box, b);
        CHECK(r.cut);
        CHECK(r.capped);
        CHECK(Closed(r.front));
        CHECK(Closed(r.back));
        CHECK(Volume(r.front) > 0.05f && Volume(r.back) > 0.05f);
        CHECK(Near(Volume(r.front) + Volume(r.back), 1.f, 2e-3f));
    }
    // くの字の折れ目: 表の側は V の上なので、まっすぐより小さい。
    BladeParams bent;
    bent.shape = BladeShape::Bent;
    bent.bendAngle = 90;
    Blade b = Flat({0, 0, 0}, {0, 1, 0});
    b.across = {1, 0, 0};
    b.line = BladeLine(bent);
    const SliceResult r = Slice(box, b);
    CHECK(r.cut && Volume(r.front) < 0.5f - 0.05f);
}

RM_TEST(MeshEdit_RepeatedCutsStayClosed) {
    MeshData piece = ShapeMesh(Shape::Sphere);
    const float whole = Volume(piece);
    float removed = 0;
    const Vec3 normals[] = {{1, 0.2f, 0}, {0, 1, 0.3f}, {0.2f, 0.1f, 1}, {-1, 0.5f, 0.4f}, {0.3f, -1, 0.2f}, {0.7f, 0.7f, 0.1f}};
    int k = 0;
    for (const Vec3& n : normals) {
        // (今のかけらの真ん中の近くを通る刃: いつも斬れる)
        space3d::ComputeBounds(piece);
        const Vec3 mid{(piece.min.x + piece.max.x) * 0.5f, (piece.min.y + piece.max.y) * 0.5f, (piece.min.z + piece.max.z) * 0.5f};
        const SliceResult r = Slice(piece, Flat({mid.x + 0.02f * static_cast<float>(k % 3), mid.y + 0.01f, mid.z - 0.01f}, n));
        ++k;
        CHECK(r.cut);
        if (!r.cut) break;
        CHECK(r.capMaterial == 1);  // 2 回目からは、前のふたと同じ番号 (マテリアルの数の後ろ)
        CHECK(Closed(r.front) && Closed(r.back));
        removed += Volume(r.front);
        piece = r.back;
        CHECK(piece.materials.size() == 2);
    }
    CHECK(Near(Volume(piece) + removed, whole, whole * 5e-3f));
    // 斬った形をまた斬る: 中心へ寄せても同じ体積。
    MeshData moved = piece;
    const Vec3 c = Recenter(moved);
    CHECK(Near(Volume(moved), Volume(piece), 1e-4f));
    CHECK(Near((moved.min.x + moved.max.x) * 0.5f, 0, 1e-5f));
    (void)c;
}

RM_TEST(MeshEdit_MissAndOpenShapesDoNotBreak) {
    // 刃が形の外: 斬らない。
    CHECK(!Slice(ShapeMesh(Shape::Box), Flat({0, 2, 0}, {0, 1, 0})).cut);
    // 面にちょうど重なる刃 (箱の上の面): 厚さの無いかけらは作らない。
    CHECK(!Slice(ShapeMesh(Shape::Box), Flat({0, 0.5f, 0}, {0, 1, 0})).cut);
    // 閉じていない形 (平面): 斬れるが、ふたは無い。
    const SliceResult r = Slice(ShapeMesh(Shape::Plane), Flat({0.5f, 0, 0}, {1, 0, 0.2f}));
    CHECK(r.cut);
    CHECK(!r.capped);
    CHECK(!r.problem.empty());
    CHECK(!r.front.indices.empty() && !r.back.indices.empty());
    // 空の形・壊れた番号。
    CHECK(!Slice(MeshData{}, Flat({0, 0, 0}, {0, 1, 0})).cut);
    MeshData broken = ShapeMesh(Shape::Box);
    broken.indices[0] = 9999;
    CHECK(!Slice(broken, Flat({0, 0, 0}, {0, 1, 0})).cut);
    // 数でない刃: 落ちない。
    Blade nan = Flat({0, 0, 0}, {0, 1, 0});
    nan.normal = {NAN, 0, 0};
    nan.line = {{NAN, 0}, {0, 0}};
    (void)Slice(ShapeMesh(Shape::Box), nan);
}

RM_TEST(MeshEdit_ArchCutThroughTheLegsMakesTwoLoops) {
    // アーチを脚の所で水平に斬る: 切り口は 2 つの輪 (左右の脚)。どちらにもふた。
    const MeshData arch = ShapeMesh(Shape::Arch);
    const SliceResult r = Slice(arch, Flat({0, -0.25f, 0}, {0, 1, 0}));
    CHECK(r.cut && r.capped);
    CHECK(Closed(r.front) && Closed(r.back));
    CHECK(Near(Volume(r.front) + Volume(r.back), Volume(arch), std::fabs(Volume(arch)) * 2e-3f));
    // 弧の頂上を水平に斬る (穴は無いが、横に長い輪)。
    const SliceResult top = Slice(arch, Flat({0, 0.45f, 0}, {0, 1, 0}));
    CHECK(top.cut && top.capped && Closed(top.back));
}

RM_TEST(MeshEdit_TriangulateSquareWithHole) {
    const std::vector<std::vector<Vec2>> loops{
        {{0, 0}, {4, 0}, {4, 4}, {0, 4}},          // 外 (反時計回り)
        {{1, 1}, {1, 3}, {3, 3}, {3, 1}},          // 穴 (時計回り)
        {{1.5f, 1.5f}, {2.5f, 1.5f}, {2.5f, 2.5f}, {1.5f, 2.5f}},  // 穴の中の島
    };
    std::vector<Vec2> all;
    for (const auto& l : loops) all.insert(all.end(), l.begin(), l.end());
    const std::vector<uint32_t> tris = TriangulateLoops(loops);
    CHECK(tris.size() % 3 == 0);
    float area = 0;
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        const float a = LoopArea(std::vector<Vec2>{all[tris[i]], all[tris[i + 1]], all[tris[i + 2]]});
        CHECK(a >= -1e-6f);  // どれも反時計回り
        area += a;
    }
    CHECK(Near(area, 16.f - 4.f + 1.f, 1e-3f));
    // 一直線に並んだ点のある輪 (箱の切り口のような): 面積 0 の三角形で切り、全部の点を使う。
    const std::vector<std::vector<Vec2>> line{{{0, 0}, {1, 0}, {2, 0}, {2, 1}, {2, 2}, {1, 2}, {0, 2}, {0, 1}}};
    const std::vector<uint32_t> t2 = TriangulateLoops(line);
    CHECK(t2.size() == 6 * 3);
    float a2 = 0;
    for (size_t i = 0; i + 2 < t2.size(); i += 3) a2 += LoopArea(std::vector<Vec2>{line[0][t2[i]], line[0][t2[i + 1]], line[0][t2[i + 2]]});
    CHECK(Near(a2, 4.f, 1e-4f));
}

RM_TEST(MeshEdit_TorusLikeCutHasHoleInTheCap) {
    // 穴の開いた輪 (外の箱から中の箱を抜いた、角の筒) を縦に斬る: ふたは穴あきの輪ではなく 2 つの四角。横に斬ると穴あきのふた。
    MeshData ring;
    auto quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        const uint32_t base = static_cast<uint32_t>(ring.vertices.size());
        for (const Vec3& p : {a, b, c, d}) ring.vertices.push_back({p, {0, 1, 0}, {0, 0}});
        for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) ring.indices.push_back(base + i);
    };
    // 外 2x2 (x, z)・内 1x1・高さ y -0.5 .. 0.5。各面は外から見て反時計回り。
    const float o = 1, in = 0.5f, y0 = -0.5f, y1 = 0.5f;
    // 外の 4 面
    quad({-o, y0, o}, {o, y0, o}, {o, y1, o}, {-o, y1, o});
    quad({o, y0, -o}, {-o, y0, -o}, {-o, y1, -o}, {o, y1, -o});
    quad({o, y0, o}, {o, y0, -o}, {o, y1, -o}, {o, y1, o});
    quad({-o, y0, -o}, {-o, y0, o}, {-o, y1, o}, {-o, y1, -o});
    // 内の 4 面 (内を向く)
    quad({in, y0, in}, {-in, y0, in}, {-in, y1, in}, {in, y1, in});
    quad({-in, y0, -in}, {in, y0, -in}, {in, y1, -in}, {-in, y1, -in});
    quad({in, y0, -in}, {in, y0, in}, {in, y1, in}, {in, y1, -in});
    quad({-in, y0, in}, {-in, y0, -in}, {-in, y1, -in}, {-in, y1, in});
    // 上と下 (穴の周りの台形 4 枚ずつ: 角どうしで辺がそろう)
    for (const float y : {y0, y1}) {
        const bool up = y > 0;
        auto flat = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) { up ? quad(a, b, c, d) : quad(d, c, b, a); };
        flat({-o, y, o}, {o, y, o}, {in, y, in}, {-in, y, in});
        flat({o, y, o}, {o, y, -o}, {in, y, -in}, {in, y, in});
        flat({o, y, -o}, {-o, y, -o}, {-in, y, -in}, {in, y, -in});
        flat({-o, y, -o}, {-o, y, o}, {-in, y, in}, {-in, y, -in});
    }
    ring.parts.push_back({0, static_cast<uint32_t>(ring.indices.size()), -1});
    CHECK(Closed(ring));
    const float whole = Volume(ring);
    CHECK(Near(whole, 4.f - 1.f, 1e-4f));
    const SliceResult flatCut = Slice(ring, Flat({0, 0.1f, 0}, {0, 1, 0}));
    CHECK(flatCut.cut && flatCut.capped);
    CHECK(Closed(flatCut.front) && Closed(flatCut.back));
    CHECK(Near(Volume(flatCut.front) + Volume(flatCut.back), whole, 2e-3f));
    CHECK(Near(Volume(flatCut.front), 3.f * 0.4f, 2e-3f));
    const SliceResult upright = Slice(ring, Flat({0.1f, 0, 0}, {1, 0, 0}));
    CHECK(upright.cut && upright.capped && Closed(upright.front) && Closed(upright.back));
    CHECK(Near(Volume(upright.front) + Volume(upright.back), whole, 2e-3f));
}

// 斬ったかけらを .glb に書き、既定の取り込みの設定で読み直すと、同じ形 (位置・法線・UV・三角形の向き・マテリアル) に戻る。
RM_TEST(MeshEdit_GlbWriteRoundTrips) {
    MeshData box = ShapeMesh(Shape::Box);
    box.materials.resize(1);
    box.materials[0].name = "木";
    box.materials[0].baseColor = {0.5f, 0.3f, 0.1f, 1};
    box.materials[0].roughness = 0.6f;
    Blade b = Flat({0.1f, 0, 0}, {1, 1, 0});
    const SliceResult r = Slice(box, b);
    CHECK(r.cut && r.capped);
    const std::string glb = WriteGlb(r.front);
    CHECK(glb.size() > 20 && glb.substr(0, 4) == "glTF");
    std::string err;
    const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(glb.data()), glb.size());
    auto back = space3d::ParseGltf(bytes, {}, &err);
    CHECK(back.has_value());
    if (!back) return;
    const asset::ModelImport imp;
    space3d::ApplyModelImport(*back, space3d::BasisOf(imp), imp.turnAround, space3d::UnitOf(imp.unit) * imp.scale);
    CHECK(Near(Volume(*back), Volume(r.front), 1e-4f));
    CHECK(Closed(*back));
    CHECK(back->indices.size() == r.front.indices.size());
    CHECK(back->materials.size() == r.front.materials.size());
    CHECK(back->materials[0].name == "木" && Near(back->materials[0].baseColor.g, 0.3f, 1e-5f) && Near(back->materials[0].roughness, 0.6f, 1e-5f));
    CHECK(back->materials[static_cast<size_t>(r.capMaterial)].name == kCapMaterialName);
    // ふたの向きも同じ (表のかけらのふたは刃の裏を向く)。
    const Vec3 n0 = CapNormal(r.front, r.capMaterial), n1 = CapNormal(*back, r.capMaterial);
    CHECK(n0.x * n1.x + n0.y * n1.y + n0.z * n1.z > 0.99f * (n0.x * n0.x + n0.y * n0.y + n0.z * n0.z));
    // 境界の箱も同じ。
    space3d::ComputeBounds(*back);
    MeshData front = r.front;
    space3d::ComputeBounds(front);
    CHECK(Near(back->min.x, front.min.x, 1e-5f) && Near(back->max.x, front.max.x, 1e-5f) && Near(back->max.y, front.max.y, 1e-5f));
}
