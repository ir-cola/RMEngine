// 関節のエディターの純粋な計算 (plugins/rm_engine/physics/editor/JointEdit.h。docs/PHYSICS_JOINTS.md 4 章) のテスト:
// 物の枠・選んだ物の関節・ワールドの形・線 (扇・円すい・範囲・ジグザグ)・印のワールド ↔ その物から見た位置・
// 「今の位置から決める」。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/physics/editor/JointEdit.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

using namespace rm;
using namespace rm::physics;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(const Vec3& a, const Vec3& b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }
float Len(Vec3 v) { return std::sqrt(JointDot(v, v)); }

template <class T>
T& AddTo(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    game_production::SceneEntity* e = s.Find(id);
    const std::string_view type = reflect::TypeOf<T>().name;
    return *static_cast<T*>(e->FindComponent(type, e->CountComponents(type) - 1)->value.Get());
}

Scene MakeScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<Joint>()},
                        {&reflect::TypeOf<Joint>()});  // (関節は 1 つの物に何個でも)
    return s;
}

size_t Count(const std::vector<JointLine>& lines, JointLinePart part) {
    return static_cast<size_t>(std::count_if(lines.begin(), lines.end(), [&](const JointLine& l) { return l.part == part; }));
}

JointFrame Moved(Vec3 origin) {
    JointFrame f;
    f.origin = origin;
    return f;
}

}  // namespace

RM_TEST(JointEditor_RotateArcZigzag) {
    // Z のまわりの 90 度: X → Y (2D の反時計回り)。軸の向きの成分は残る。
    CHECK(Near(RotateAround({1, 0, 0}, {0, 0, 1}, 90), {0, 1, 0}));
    CHECK(Near(RotateAround({1, 0, 1}, {0, 0, 1}, 180), {-1, 0, 1}));
    // 垂直な向き: 長さ 1 で軸に垂直。
    for (const Vec3 a : {Vec3{0, 1, 0}, Vec3{1, 0, 0}, Vec3{0, 0, 1}, Vec3{0.6f, 0.8f, 0}}) {
        const Vec3 p = PerpendicularTo(a);
        CHECK(Near(Len(p), 1));
        CHECK(Near(JointDot(p, a), 0));
    }
    // 円弧: 端は from を回した所、半径はどこも同じ。逆に渡しても同じ範囲。360 度より広くは回らない。
    const std::vector<Vec3> arc = ArcPoints({1, 2, 0}, {0, 0, 1}, {1, 0, 0}, 2, -90, 90);
    CHECK(arc.size() == 25);  // (180 度 / 7.5 度 = 24 区間)
    CHECK(Near(arc.front(), {1, 0, 0}));
    CHECK(Near(arc.back(), {1, 4, 0}));
    for (const Vec3& p : arc) CHECK(Near(Len(JointSub(p, {1, 2, 0})), 2));
    CHECK(ArcPoints({0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 1, 90, -90).size() == 25);
    CHECK(ArcPoints({0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 1, 0, 1000).size() == 49);  // (多くても 48 区間)
    CHECK(ArcPoints({0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 1, 0, 0).size() == 2);
    // ジグザグ: 端は a と b、横には幅までしか出ない、`teeth` 回折る。
    const std::vector<Vec3> zig = ZigzagPoints({0, 0, 0}, {10, 0, 0}, {0, 1, 0}, 0.5f, 4);
    CHECK(zig.size() == 4 * 2 + 4);
    CHECK(Near(zig.front(), {0, 0, 0}));
    CHECK(Near(zig.back(), {10, 0, 0}));
    for (const Vec3& p : zig) CHECK(std::fabs(p.y) <= 0.5f + 1e-4f && Near(p.z, 0));
    CHECK(Near(zig[2].y, 0.5f));
    CHECK(Near(zig[3].y, -0.5f));
    // 横の向きが線と同じ・短すぎる: それでも端はつながる。
    CHECK(ZigzagPoints({0, 0, 0}, {0, 3, 0}, {0, 1, 0}, 0.5f, 4).size() == 12);
    CHECK(ZigzagPoints({1, 1, 1}, {1, 1, 1}, {0, 1, 0}, 0.5f, 4).size() == 2);
}

RM_TEST(JointEditor_PlacesAndShownJoints) {
    Scene s = MakeScene();
    const int parent = s.Create("親");
    const int door = s.Create("扉", parent);
    const int nothing = s.Create("位置の無い物");
    const int flat = s.Create("2D の物");
    AddTo<space3d::Transform>(s, parent).position = {10, 0, 0};
    space3d::Transform& t = AddTo<space3d::Transform>(s, door);
    t.position = {1, 2, 3};
    t.scale = {2, 2, 2};
    space2d::Transform2D& t2 = AddTo<space2d::Transform2D>(s, flat);
    t2.position = {5, 6};
    t2.rotation = 90;
    // 親から順に: 親の位置 + 自分の位置。大きさは枠の軸の長さ。
    const auto p = PlaceOfEntity(s, door);
    CHECK(p && !p->flat);
    const JointFrame f = JointFrameOf(*p);
    CHECK(Near(f.origin, {11, 2, 3}));
    CHECK(Near(ToWorldPoint(f, {1, 0, 0}), {13, 2, 3}));
    CHECK(!PlaceOfEntity(s, nothing));
    CHECK(!PlaceOfEntity(s, 9999));
    // 2D: 平面の X-Y、反時計回り 90 度で X が Y に。
    const auto q = PlaceOfEntity(s, flat);
    CHECK(q && q->flat);
    const JointFrame g = JointFrameOf(*q);
    CHECK(Near(g.origin, {5, 6, 0}));
    CHECK(Near(ToWorldPoint(g, {1, 0, 0}), {5, 7, 0}));
    CHECK(Near(g.z, {0, 0, 1}));

    // 選んだ物の関節: 部品の順に番号つき。同じ物を 2 回選んでも 1 回。関節の無い物は出ない。
    AddTo<Joint>(s, door).other.id = static_cast<uint64_t>(parent);
    AddTo<Joint>(s, door).kind = JointKind::Spring;
    CHECK((ShownJoints(s, std::vector<int>{door, nothing, door}) == std::vector<JointRef>{{door, 0}, {door, 1}}));
    CHECK(ShownJoints(s, std::vector<int>{parent}).empty());
    CHECK(JointOn(s, door, 1)->kind == JointKind::Spring);
    CHECK(!JointOn(s, door, 2));
    CHECK(JointOtherId(*JointOn(s, door, 0)) == parent);
    // シーンの中の形: 相手の枠もある。相手が見つからない: 世界。
    const auto pose = PoseInScene(s, door, *JointOn(s, door, 0));
    CHECK(pose && pose->other && Near(pose->other->origin, {10, 0, 0}));
    Joint lost = *JointOn(s, door, 0);
    lost.other.id = 12345;
    CHECK(!PoseInScene(s, door, lost)->other);
    CHECK(!PoseInScene(s, nothing, lost));
}

RM_TEST(JointEditor_PoseAxisAndArm) {
    // 3D のヒンジ: 点と軸はこの物の枠で (大きさは点だけにかかる。軸は長さ 1)。扇の 0 度は点から物の真ん中へ。
    JointFrame self = Moved({0, 0, 0});
    self.x = {2, 0, 0};
    self.y = {0, 2, 0};
    self.z = {0, 0, 2};
    Joint j;
    j.kind = JointKind::Hinge;
    j.anchor = {0.5f, 0, 0};
    j.axis = {0, 3, 0};
    const JointPose p = MakeJointPose(j, self, false, std::nullopt);
    CHECK(Near(p.anchor, {1, 0, 0}));
    CHECK(Near(p.axis, {0, 1, 0}));
    CHECK(Near(p.arm, {-1, 0, 0}));
    CHECK(!p.other);
    // 点が真ん中に重なる: 扇の 0 度は物の横 (X を軸に垂直にしたもの)。
    j.anchor = {0, 0, 0};
    CHECK(Near(MakeJointPose(j, self, false, std::nullopt).arm, {1, 0, 0}));
    // 軸が長さ 0: 作れないので上 (Y)。
    j.axis = {0, 0, 0};
    CHECK(Near(MakeJointPose(j, self, false, std::nullopt).axis, {0, 1, 0}));

    // 2D: ヒンジ・玉の軸はいつも奥行き。スライダーの軸は平面の中に入れる。
    const JointFrame flat = Moved({3, 4, 0});
    j.axis = {1, 0, 0};
    CHECK(Near(MakeJointPose(j, flat, true, std::nullopt).axis, {0, 0, 1}));
    j.kind = JointKind::Ball;
    CHECK(Near(MakeJointPose(j, flat, true, std::nullopt).axis, {0, 0, 1}));
    j.kind = JointKind::Slider;
    j.axis = {1, 1, 5};
    CHECK(Near(MakeJointPose(j, flat, true, std::nullopt).axis, {0.70710678f, 0.70710678f, 0}));
    j.axis = {0, 0, 1};  // (平面に入らない: この物の横)
    CHECK(Near(MakeJointPose(j, flat, true, std::nullopt).axis, {1, 0, 0}));

    // ばねの相手の点: 相手から見た位置 (相手が世界: ワールドそのもの)。
    j.kind = JointKind::Spring;
    j.otherAnchor = {1, 0, 0};
    CHECK(Near(MakeJointPose(j, self, false, Moved({0, 5, 0})).otherAnchor, {1, 5, 0}));
    CHECK(Near(MakeJointPose(j, self, false, std::nullopt).otherAnchor, {1, 0, 0}));
}

RM_TEST(JointEditor_Lines) {
    const JointFrame self = Moved({0, 0, 0});
    const JointFrame other = Moved({4, 0, 0});
    const Vec3 view{0, 0, 1};
    std::vector<JointLine> lines;
    // 固定: 相手への線だけ (点が真ん中: 真ん中 → 点の線は無い)。世界とつなぐ: 何も無い。
    Joint j;
    j.kind = JointKind::Fixed;
    JointLines(MakeJointPose(j, self, false, other), 1, view, lines);
    CHECK(lines.size() == 1 && lines[0].part == JointLinePart::Link && Near(lines[0].b, {4, 0, 0}));
    lines.clear();
    JointLines(MakeJointPose(j, self, false, std::nullopt), 1, view, lines);
    CHECK(lines.empty());
    // 大きさが 0: 描かない。
    JointLines(MakeJointPose(j, self, false, other), 0, view, lines);
    CHECK(lines.empty());

    // ヒンジ: 軸の矢印 (3D: 軸 + 矢じり 4 本)。制限すると扇 (端は点から size * 0.8)。
    j.kind = JointKind::Hinge;
    j.anchor = {-1, 0, 0};
    j.axis = {0, 0, 1};
    j.limit = false;
    JointLines(MakeJointPose(j, self, false, std::nullopt), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Axis) == 5);
    CHECK(Count(lines, JointLinePart::Limit) == 0);
    lines.clear();
    j.limit = true;
    j.limitMin = 0;
    j.limitMax = 90;
    JointLines(MakeJointPose(j, self, false, std::nullopt), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Limit) == 12 + 2);  // (90 度 = 12 区間 + 点からの 2 本)
    // 扇は点から真ん中への向き (+X) から、Z のまわりに 90 度 (+Y) まで。
    bool start = false, end = false;
    for (const JointLine& l : lines) {
        if (l.part != JointLinePart::Limit) continue;
        start |= Near(l.b, {-0.2f, 0, 0});
        end |= Near(l.a, {-1, 0.8f, 0});
    }
    CHECK(start && end);
    // 2D のヒンジ: 軸は描かない。扇は平面の中。
    lines.clear();
    JointLines(MakeJointPose(j, self, true, std::nullopt), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Axis) == 0);
    CHECK(Count(lines, JointLinePart::Limit) == 14);
    for (const JointLine& l : lines) CHECK(Near(l.a.z, 0) && Near(l.b.z, 0));

    // 玉: 円すいの角度 0 は制限なし (円すいを描かない)。あると輪 (48 区間) と点からの 4 本。2D では ± の扇。
    j.kind = JointKind::Ball;
    j.coneAngle = 0;
    lines.clear();
    JointLines(MakeJointPose(j, self, false, std::nullopt), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Limit) == 0);
    j.coneAngle = 30;
    lines.clear();
    JointLines(MakeJointPose(j, self, false, std::nullopt), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Limit) == 48 + 4);
    for (const JointLine& l : lines) {
        if (l.part != JointLinePart::Limit) continue;
        // (どの点も、つなぐ点から size * 0.8 の所か、つなぐ点そのもの)
        for (const Vec3 v : {l.a, l.b}) CHECK(Near(Len(JointSub(v, {-1, 0, 0})), 0.8f) || Near(v, {-1, 0, 0}));
    }
    lines.clear();
    JointLines(MakeJointPose(j, self, true, std::nullopt), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Limit) == 8 + 2);  // (60 度 = 8 区間)

    // スライダー: 範囲の線は点 + 軸 × 下 .. 上 (逆でも同じ)。端に印。
    j.kind = JointKind::Slider;
    j.axis = {1, 0, 0};
    j.limitMin = 2;
    j.limitMax = -1;
    lines.clear();
    JointLines(MakeJointPose(j, self, false, std::nullopt), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Limit) == 3);
    const auto range = std::find_if(lines.begin(), lines.end(), [](const JointLine& l) { return l.part == JointLinePart::Limit; });
    CHECK(Near(range->a, {-2, 0, 0}) && Near(range->b, {1, 0, 0}));

    // ばね: 点 → 相手の点のジグザグ (8 回折る) と、相手の点 → 相手の真ん中。
    j.kind = JointKind::Spring;
    j.anchor = {0, 0, 0};
    j.otherAnchor = {0, 1, 0};
    lines.clear();
    JointLines(MakeJointPose(j, self, false, other), 1, view, lines);
    CHECK(Count(lines, JointLinePart::Spring) == 8 * 2 + 3);
    CHECK(Count(lines, JointLinePart::Link) == 1);
    const auto first = std::find_if(lines.begin(), lines.end(), [](const JointLine& l) { return l.part == JointLinePart::Spring; });
    CHECK(Near(first->a, {0, 0, 0}));
    CHECK(Count(lines, JointLinePart::Axis) == 0);
}

RM_TEST(JointEditor_HandlesRoundTrip) {
    JointFrame self = Moved({1, 2, 3});
    self.x = {0, 2, 0};
    self.y = {-2, 0, 0};
    self.z = {0, 0, 2};
    JointFrame other = Moved({-5, 0, 0});
    other.x = {0, 0, 1};
    other.y = {0, 1, 0};
    other.z = {-1, 0, 0};
    Joint j;
    j.kind = JointKind::Spring;
    j.anchor = {0.5f, -1, 2};
    j.otherAnchor = {3, 4, 5};
    const JointPose p = MakeJointPose(j, self, false, other);
    // 印のワールド → その物 (相手) から見た位置で、元の値に戻る。
    CHECK(Near(*HandleLocal(p, false, HandleWorld(p, false)), j.anchor));
    CHECK(Near(*HandleLocal(p, true, HandleWorld(p, true)), j.otherAnchor));
    // 相手が世界: ワールドそのもの。
    const JointPose w = MakeJointPose(j, self, false, std::nullopt);
    CHECK(Near(*HandleLocal(w, true, {7, 8, 9}), {7, 8, 9}));
    // つぶれた枠: 決められない。
    JointFrame squashed = self;
    squashed.z = {0, 0, 0};
    CHECK(!HandleLocal(MakeJointPose(j, squashed, false, other), false, {0, 0, 0}));
}

RM_TEST(JointEditor_FromCurrentPlace) {
    JointFrame self = Moved({0, 0, 0});
    self.x = {2, 0, 0};
    self.y = {0, 2, 0};
    self.z = {0, 0, 2};
    const JointFrame other = Moved({4, 2, 0});
    Joint j;
    j.kind = JointKind::Hinge;
    j.anchor = {9, 9, 9};
    j.length = 3;
    // ばね以外: 2 つの物の真ん中 (2, 1, 0)。この物から見ると大きさ 2 で割った所、相手から見ると相手の原点から。
    auto r = JointFromCurrentPlace(j, self, other);
    CHECK(r && Near(r->anchor, {1, 0.5f, 0}) && Near(r->otherAnchor, {-2, -1, 0}) && Near(r->length, 3));
    CHECK(Near(ToWorldPoint(self, r->anchor), ToWorldPoint(other, r->otherAnchor)));
    // 相手が世界: この物の所 (ワールドの点はそのまま相手の点に)。
    JointFrame moved = self;
    moved.origin = {1, 1, 1};
    r = JointFromCurrentPlace(j, moved, std::nullopt);
    CHECK(r && Near(r->anchor, {0, 0, 0}) && Near(r->otherAnchor, {1, 1, 1}));
    // ばね: 端はそのまま、長さを今の 2 つの端の距離に。
    j.kind = JointKind::Spring;
    j.anchor = {0, 0, 0};
    j.otherAnchor = {0, 1, 0};
    r = JointFromCurrentPlace(j, self, other);
    CHECK(r && Near(r->anchor, {0, 0, 0}) && Near(r->otherAnchor, {0, 1, 0}) && Near(r->length, 5));  // ((0,0,0) → (4,3,0))
    // 相手が世界のばね: 相手の点はワールドの点。
    j.otherAnchor = {0, 0, 2};
    r = JointFromCurrentPlace(j, self, std::nullopt);
    CHECK(r && Near(r->length, 2));
    // つぶれた枠: 決められない。
    j.kind = JointKind::Ball;
    JointFrame squashed = self;
    squashed.y = {0, 0, 0};
    CHECK(!JointFromCurrentPlace(j, squashed, other));
}
