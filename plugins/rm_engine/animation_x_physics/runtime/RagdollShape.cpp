#include "rm_engine/animation_x_physics/runtime/RagdollShape.h"

#include "rm_engine/animation3d/runtime/Pose.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>

namespace rm::animation_x_physics {

namespace {

using space3d::Mat4;
using space3d::Quat;

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dist(Vec3 a, Vec3 b) { return space3d::Length(Sub(a, b)); }
Vec3 PositionOf(const Mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }

constexpr float kDeg = std::numbers::pi_v<float> / 180.f;

// 名前を言葉に: 英数字の外で切り、小文字 → 大文字・文字 ↔ 数字の変わり目でも切る。小文字にする。
std::vector<std::string> Words(std::string_view name) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        if (!cur.empty()) out.push_back(std::exchange(cur, {}));
    };
    char prev = 0;
    for (const char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (!std::isalnum(c)) {
            flush();
            prev = 0;
            continue;
        }
        const bool upper = std::isupper(c) != 0, digit = std::isdigit(c) != 0;
        const unsigned char p = static_cast<unsigned char>(prev);
        if (prev && ((upper && std::islower(p)) || (digit != (std::isdigit(p) != 0)))) flush();
        cur.push_back(static_cast<char>(std::tolower(c)));
        prev = ch;
    }
    flush();
    return out;
}

struct RoleInfo {
    float radius;     // 背の高さに対する太さ (半径)
    float mass;       // 重さの割合 (合わせて 1 にする前)
    float swing, swingSide, twist, bendCenter;  // 度
};

RoleInfo InfoOf(BoneRole role, bool chest) {
    switch (role) {
        case BoneRole::Pelvis: return {0.075f, 0.15f, 0, 0, 0, 0};
        case BoneRole::Spine: return chest ? RoleInfo{0.085f, 0.16f, 25, 20, 20, 0} : RoleInfo{0.08f, 0.14f, 25, 20, 20, 0};
        case BoneRole::Head: return {0.06f, 0.08f, 40, 35, 45, 0};
        case BoneRole::UpperArm: return {0.03f, 0.03f, 85, 85, 50, 0};
        case BoneRole::LowerArm: return {0.027f, 0.02f, 68, 8, 45, 65};   // (肘は前へだけ)
        case BoneRole::Hand: return {0.028f, 0.007f, 45, 30, 10, 0};
        case BoneRole::UpperLeg: return {0.05f, 0.1f, 70, 30, 20, 15};
        case BoneRole::LowerLeg: return {0.038f, 0.045f, 68, 5, 5, -65};  // (膝は後ろへだけ)
        case BoneRole::Foot: return {0.03f, 0.015f, 30, 15, 5, 0};
        default: return {0.04f, 0.05f, 35, 35, 15, 0};
    }
}

// 休みの空間の骨の位置 (scale 倍)。
std::vector<Vec3> RestPositions(const std::vector<Mat4>& rest, float scale) {
    std::vector<Vec3> out;
    out.reserve(rest.size());
    for (const Mat4& m : rest) out.push_back(Mul(PositionOf(m), scale));
    return out;
}

bool IsDescendant(const space3d::Skeleton& s, int bone, int of) {
    for (int b = bone, guard = 0; b >= 0 && guard <= static_cast<int>(s.bones.size()); ++guard) {
        if (b == of) return true;
        const int up = s.bones[static_cast<size_t>(b)].parent;
        if (up >= b) return false;  // (壊れた木)
        b = up;
    }
    return false;
}

// `bone` の上で一番近い `chosen` の骨 (無い: -1)。
int NearestChosenAncestor(const space3d::Skeleton& s, int bone, const std::vector<bool>& chosen) {
    int b = s.bones[static_cast<size_t>(bone)].parent;
    for (int guard = 0; b >= 0 && guard <= static_cast<int>(s.bones.size()); ++guard) {
        if (chosen[static_cast<size_t>(b)]) return b;
        const int up = s.bones[static_cast<size_t>(b)].parent;
        if (up >= b) return -1;
        b = up;
    }
    return -1;
}

float HeightOf(const std::vector<Vec3>& pos) {
    if (pos.empty()) return 1;
    Vec3 lo = pos[0], hi = pos[0];
    for (const Vec3& p : pos) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const float h = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
    return h > 1e-4f ? h : 1.f;
}

// 体の骨 `bone` の端 (休みの空間): docs/RAGDOLL.md 4 章。`chosen`: 体のある骨。
//   子の体があれば: 親の体があるならその向きに一番近い子の体、無ければ下の骨が一番多い子の体。背骨は途中の首まで
//   子の体が無ければ: 一番遠い子孫。それも無ければ: 親の体からの向きに、親の体の長さの半分
struct Segment {
    Vec3 end{0, 0, 0};
    bool found = false;
};
Segment SegmentOf(const space3d::Skeleton& s, const std::vector<Vec3>& pos, const std::vector<bool>& chosen, int bone, float height) {
    const size_t n = s.bones.size();
    const Vec3 at = pos[static_cast<size_t>(bone)];
    const int parentPart = NearestChosenAncestor(s, bone, chosen);
    std::vector<int> kids;
    for (size_t i = static_cast<size_t>(bone) + 1; i < n; ++i) {
        if (chosen[i] && NearestChosenAncestor(s, static_cast<int>(i), chosen) == bone) kids.push_back(static_cast<int>(i));
    }
    auto subtree = [&](int b) {
        int count = 0;
        for (size_t i = static_cast<size_t>(b); i < n; ++i) count += IsDescendant(s, static_cast<int>(i), b) ? 1 : 0;
        return count;
    };
    int pick = -1;
    if (!kids.empty()) {
        if (parentPart >= 0) {
            const Vec3 along = space3d::Normalize(Sub(at, pos[static_cast<size_t>(parentPart)]));
            float best = -2;
            for (int k : kids) {
                const float d = space3d::Dot(space3d::Normalize(Sub(pos[static_cast<size_t>(k)], at)), along);
                if (d > best) best = d, pick = k;
            }
        } else {
            int most = -1;
            for (int k : kids) {
                if (const int c = subtree(k); c > most) most = c, pick = k;
            }
        }
    }
    if (pick >= 0) {
        Vec3 end = pos[static_cast<size_t>(pick)];
        // 背骨: 途中に首があれば、そこまで (胸のカプセルが首を通って頭まで伸びない)。
        if (RoleOf(s.bones[static_cast<size_t>(bone)].name) == BoneRole::Spine) {
            for (int b = s.bones[static_cast<size_t>(pick)].parent; b > bone; b = s.bones[static_cast<size_t>(b)].parent) {
                if (RoleOf(s.bones[static_cast<size_t>(b)].name) == BoneRole::Neck) end = pos[static_cast<size_t>(b)];
            }
        }
        if (Dist(end, at) > 1e-4f) return {end, true};
    }
    // 子の体が無い: 一番遠い子孫。
    float far = 0;
    Vec3 farEnd = at;
    for (size_t i = static_cast<size_t>(bone) + 1; i < n; ++i) {
        if (!IsDescendant(s, static_cast<int>(i), bone)) continue;
        if (const float d = Dist(pos[i], at); d > far) far = d, farEnd = pos[i];
    }
    if (far > height * 0.02f) return {farEnd, true};
    // 何も無い (頭の先・手の先): 親の体からの向きに、親までの半分 (親も無ければ上へ背の 5%)。
    if (parentPart >= 0) {
        const Vec3 from = pos[static_cast<size_t>(parentPart)];
        const float len = std::max(Dist(at, from) * 0.5f, height * 0.03f);
        return {Add(at, Mul(space3d::Normalize(Sub(at, from)), len)), false};
    }
    return {Add(at, {0, height * 0.05f, 0}), false};
}

// 骨 `bone` が動かす頂点の箱から、向き `dirLocal` (骨の空間・長さ 1) に直角な太さ (m)。箱が無い: 0。
float BoundsRadius(const space3d::SkinData& skin, const Mat4& restBone, int bone, Vec3 dirLocal, float scale) {
    const size_t b = static_cast<size_t>(bone);
    if (b >= skin.boundsMin.size() || b >= skin.boundsMax.size()) return 0;
    const Vec3 lo = skin.boundsMin[b], hi = skin.boundsMax[b];
    if (!(lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z)) return 0;
    // (箱は骨の空間: 骨の行列の大きさと物の大きさを掛けて m に)
    const space3d::BoneTRS trs = space3d::DecomposeTRS(restBone);
    const Vec3 h{(hi.x - lo.x) * 0.5f * std::fabs(trs.s.x) * scale, (hi.y - lo.y) * 0.5f * std::fabs(trs.s.y) * scale,
                 (hi.z - lo.z) * 0.5f * std::fabs(trs.s.z) * scale};
    const float along = h.x * std::fabs(dirLocal.x) + h.y * std::fabs(dirLocal.y) + h.z * std::fabs(dirLocal.z);
    const float all = h.x * h.x + h.y * h.y + h.z * h.z;
    return std::sqrt(std::max(0.f, all - along * along) * 0.5f);
}

}  // namespace

bool SameBone(std::string_view name, std::string_view asked) {
    if (asked.empty()) return false;
    if (name == asked) return true;
    if (name.size() <= asked.size() || !name.ends_with(asked)) return false;
    const char before = name[name.size() - asked.size() - 1];
    return before == ':' || before == '|' || before == '/';
}

BoneRole RoleOf(std::string_view bone, int* side) {
    int sd = 0;
    std::string key;
    for (const std::string& word : Words(bone)) {
        if (word == "l" || word == "left") {
            sd = -1;
        } else if (word == "r" || word == "right") {
            sd = 1;
        } else if (word == "mixamorig" || word == "j" || word == "bip" || word == "c" || word == "def" || word == "org" || word == "cc" ||
                   word == "base" || word == "b" || std::isdigit(static_cast<unsigned char>(word[0]))) {
            // 前置き・番号 (mixamorig:・J_Bip_C_・Bip01・DEF-・CC_Base_・spine_01)
        } else {
            key += word;
        }
    }
    if (side) *side = sd;
    if (key == "hips" || key == "hip" || key == "pelvis") return sd == 0 ? BoneRole::Pelvis : BoneRole::None;
    if (key == "spine" || key == "chest" || key == "upperchest" || key == "torso") return sd == 0 ? BoneRole::Spine : BoneRole::None;
    if (key == "neck") return sd == 0 ? BoneRole::Neck : BoneRole::None;
    if (key == "head") return sd == 0 ? BoneRole::Head : BoneRole::None;
    if (sd == 0) return BoneRole::None;
    if (key == "upperarm" || key == "arm" || key == "uparm") return BoneRole::UpperArm;
    if (key == "forearm" || key == "lowerarm") return BoneRole::LowerArm;
    if (key == "hand") return BoneRole::Hand;
    if (key == "thigh" || key == "upleg" || key == "upperleg") return BoneRole::UpperLeg;
    if (key == "calf" || key == "shin" || key == "lowerleg" || key == "leg" || key == "knee") return BoneRole::LowerLeg;
    if (key == "foot" || key == "ankle") return BoneRole::Foot;
    return BoneRole::None;
}

std::vector<Mat4> RestModel(const space3d::SkinData& skin) {
    std::vector<Mat4> out;
    animation3d::ModelMatrices(skin.skeleton, animation3d::RestPose(skin.skeleton), out);
    if (skin.inverseBind.size() == out.size()) {
        std::vector<Mat4> bind(out.size());
        for (size_t i = 0; i < out.size(); ++i) {
            const auto inv = space3d::Inverse(skin.inverseBind[i]);
            if (!inv) return out;
            bind[i] = *inv;
        }
        return bind;
    }
    return out;
}

std::vector<RagdollPart> AutoParts(const space3d::SkinData& skin, float scale, float totalMass) {
    const space3d::Skeleton& s = skin.skeleton;
    const size_t n = s.bones.size();
    if (n == 0) return {};
    if (!(scale > 0) || !std::isfinite(scale)) scale = 1;
    if (!(totalMass > 0) || !std::isfinite(totalMass)) totalMass = 70;
    const std::vector<Mat4> rest = RestModel(skin);
    const std::vector<Vec3> pos = RestPositions(rest, scale);
    const float height = HeightOf(pos);
    std::vector<int> depth(n, 0);
    for (size_t i = 0; i < n; ++i) {
        const int up = s.bones[i].parent;
        depth[i] = up >= 0 && static_cast<size_t>(up) < i ? depth[static_cast<size_t>(up)] + 1 : 0;
    }
    // 人型: 役ごとに一番浅い骨。
    std::vector<BoneRole> role(n, BoneRole::None);
    std::vector<int> side(n, 0);
    for (size_t i = 0; i < n; ++i) role[i] = RoleOf(s.bones[i].name, &side[i]);
    auto shallowest = [&](BoneRole r, int sd) {
        int best = -1;
        for (size_t i = 0; i < n; ++i) {
            if (role[i] == r && side[i] == sd && (best < 0 || depth[i] < depth[static_cast<size_t>(best)])) best = static_cast<int>(i);
        }
        return best;
    };
    std::vector<bool> chosen(n, false);
    std::vector<bool> chest(n, false);
    const int pelvis = shallowest(BoneRole::Pelvis, 0), head = shallowest(BoneRole::Head, 0);
    int limbs = 0;
    std::vector<int> picked;
    if (pelvis >= 0 && head >= 0 && IsDescendant(s, head, pelvis)) {
        for (const BoneRole r : {BoneRole::UpperArm, BoneRole::UpperLeg}) {
            for (const int sd : {-1, 1}) limbs += shallowest(r, sd) >= 0 ? 1 : 0;
        }
    }
    const bool humanoid = limbs >= 2;
    if (humanoid) {
        picked.push_back(pelvis);
        picked.push_back(head);
        // 背骨: 腰と頭の間のもの。2 つまで (一番下と一番上 = 胸)。
        std::vector<int> spines;
        for (size_t i = 0; i < n; ++i) {
            const int b = static_cast<int>(i);
            if (role[i] == BoneRole::Spine && b != pelvis && IsDescendant(s, b, pelvis) && IsDescendant(s, head, b)) spines.push_back(b);
        }
        if (!spines.empty()) picked.push_back(spines.front());
        if (spines.size() >= 2) {
            picked.push_back(spines.back());
            chest[static_cast<size_t>(spines.back())] = true;
        }
        for (const BoneRole r : {BoneRole::UpperArm, BoneRole::LowerArm, BoneRole::Hand, BoneRole::UpperLeg, BoneRole::LowerLeg, BoneRole::Foot}) {
            for (const int sd : {-1, 1}) {
                if (const int b = shallowest(r, sd); b >= 0) picked.push_back(b);
            }
        }
    } else {
        // 人型でない: 根と、子までの長さが背の 8% 以上の骨 (長い順に 24 本まで)。
        std::vector<std::pair<float, int>> longest;
        for (size_t i = 0; i < n; ++i) {
            float reach = 0;
            for (size_t k = i + 1; k < n; ++k) {
                if (s.bones[k].parent == static_cast<int>(i)) reach = std::max(reach, Dist(pos[k], pos[i]));
            }
            if (depth[i] == 0) {
                picked.push_back(static_cast<int>(i));
            } else if (reach >= height * 0.08f) {
                longest.push_back({reach, static_cast<int>(i)});
            }
        }
        std::sort(longest.begin(), longest.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t k = 0; k < longest.size() && picked.size() < 24; ++k) picked.push_back(longest[k].second);
        // 根は 1 つだけ (骨の木が何本もある: 一番下の骨が多いもの)。
        if (std::count_if(picked.begin(), picked.end(), [&](int b) { return depth[static_cast<size_t>(b)] == 0; }) > 1) {
            int keep = -1, most = -1;
            for (int b : picked) {
                if (depth[static_cast<size_t>(b)] != 0) continue;
                int count = 0;
                for (size_t k = 0; k < n; ++k) count += IsDescendant(s, static_cast<int>(k), b) ? 1 : 0;
                if (count > most) most = count, keep = b;
            }
            std::erase_if(picked, [&](int b) { return depth[static_cast<size_t>(b)] == 0 && b != keep; });
        }
    }
    for (int b : picked) chosen[static_cast<size_t>(b)] = true;
    std::vector<RagdollPart> out;
    std::vector<float> weight;
    for (size_t i = 0; i < n; ++i) {
        if (!chosen[i]) continue;
        const int b = static_cast<int>(i);
        const Segment seg = SegmentOf(s, pos, chosen, b, height);
        const float length = Dist(seg.end, pos[i]);
        const BoneRole r = humanoid ? role[i] : BoneRole::None;
        const RoleInfo info = InfoOf(r, chest[i]);
        const space3d::BoneTRS trs = space3d::DecomposeTRS(rest[i]);
        const Vec3 dirLocal = space3d::QuatRotate(space3d::QuatConjugate(space3d::QuatNormalize(trs.r)), space3d::Normalize(Sub(seg.end, pos[i])));
        float radius = humanoid ? info.radius * height : std::max(length * 0.25f, height * 0.01f);
        if (const float fromBox = BoundsRadius(skin, rest[i], b, dirLocal, scale); fromBox > 0) {
            radius = std::clamp(fromBox * 0.8f, radius * 0.5f, radius * 1.5f);
        }
        // 手足は玉にしない (長さの半分より細く)。腰・頭・手・足・人型でないものは玉でもよい。
        if (r == BoneRole::UpperArm || r == BoneRole::LowerArm || r == BoneRole::UpperLeg || r == BoneRole::LowerLeg) {
            radius = std::min(radius, length * 0.45f);
        }
        radius = std::max(radius, 0.005f);
        RagdollPart p;
        p.bone = s.bones[i].name;
        p.radius = std::round(radius * 1000.f) / 1000.f;
        p.length = 0;
        p.swing = info.swing;
        p.swingSide = info.swingSide;
        p.twist = info.twist;
        p.bendCenter = info.bendCenter;
        out.push_back(p);
        weight.push_back(humanoid ? info.mass : std::max(length, radius) * radius * radius);
    }
    float sum = 0;
    for (float wgt : weight) sum += wgt;
    for (size_t k = 0; k < out.size(); ++k) {
        const float m = sum > 0 ? totalMass * weight[k] / sum : totalMass / static_cast<float>(out.size());
        out[k].mass = std::max(0.01f, std::round(m * 100.f) / 100.f);
    }
    return out;
}

RagdollShapeResult BuildShape(const space3d::SkinData& skin, std::span<const RagdollPart> partsIn, float scale, std::string_view fromBone,
                              float totalMass) {
    RagdollShapeResult result;
    const space3d::Skeleton& s = skin.skeleton;
    const size_t n = s.bones.size();
    if (n == 0) return result;
    if (!(scale > 0) || !std::isfinite(scale)) scale = 1;
    std::vector<RagdollPart> automatic;
    if (partsIn.empty()) {
        automatic = AutoParts(skin, scale, totalMass);
        partsIn = automatic;
    }
    // 骨の番号へ (無い骨・同じ骨の 2 つ目は外す)。骨の番号の順 = 親が先。
    std::vector<const RagdollPart*> of(n, nullptr);
    for (const RagdollPart& p : partsIn) {
        const int b = s.Find(p.bone);
        if (b < 0) {
            result.problems.push_back(std::format("モデルに骨「{}」がありません", p.bone));
        } else if (of[static_cast<size_t>(b)]) {
            result.problems.push_back(std::format("骨「{}」の体が 2 つあります (2 つ目は使いません)", p.bone));
        } else {
            of[static_cast<size_t>(b)] = &p;
        }
    }
    std::vector<bool> chosen(n, false);
    for (size_t i = 0; i < n; ++i) chosen[i] = of[i] != nullptr;
    const std::vector<Mat4> rest = RestModel(skin);
    const std::vector<Vec3> pos = RestPositions(rest, scale);
    const float height = HeightOf(pos);
    std::vector<int> index(n, -1);  // 骨 → 体の番号
    for (size_t i = 0; i < n; ++i) {
        if (!of[i]) continue;
        const RagdollPart& p = *of[i];
        const int b = static_cast<int>(i);
        PartShape shape;
        shape.bone = b;
        shape.name = s.bones[i].name;
        const int up = NearestChosenAncestor(s, b, chosen);
        shape.parent = up >= 0 ? index[static_cast<size_t>(up)] : -1;
        const space3d::BoneTRS trs = space3d::DecomposeTRS(rest[i]);
        shape.restPosition = pos[i];
        shape.restRotation = space3d::QuatNormalize(trs.r);
        const Segment seg = SegmentOf(s, pos, chosen, b, height);
        Vec3 dir = space3d::Normalize(Sub(seg.end, pos[i]));
        if (space3d::Length(dir) < 0.5f) dir = {0, 1, 0};
        shape.length = p.length > 0 ? p.length : Dist(seg.end, pos[i]);
        // 前後に曲がる軸: 向きとモデルの前 (+Z) の外積 (平行なら上 (+Y) と)。+ に回すと前へ曲がる。
        Vec3 bend = space3d::Cross(dir, {0, 0, 1});
        if (space3d::Length(bend) < 0.2f) bend = space3d::Cross(dir, {0, 1, 0});
        bend = space3d::Normalize(bend);
        const Quat toLocal = space3d::QuatConjugate(shape.restRotation);
        shape.dir = space3d::Normalize(space3d::QuatRotate(toLocal, dir));
        shape.bend = space3d::Normalize(space3d::QuatRotate(toLocal, bend));
        shape.radius = std::max(p.radius, 0.005f);
        shape.mass = std::max(p.mass, 0.01f);
        shape.swing = std::clamp(p.swing, 1.f, 179.f) * kDeg;
        shape.swingSide = std::clamp(p.swingSide, 1.f, 179.f) * kDeg;
        shape.twist = std::clamp(p.twist, 1.f, 179.f) * kDeg;
        shape.bendCenter = std::clamp(p.bendCenter, -179.f, 179.f) * kDeg;
        index[i] = static_cast<int>(result.parts.size());
        result.parts.push_back(std::move(shape));
    }
    if (fromBone.empty() || result.parts.empty()) return result;
    // この骨から下だけ: その骨の下の体と、上の端 (その骨の上で一番近い体)。
    const int from = s.Find(fromBone);
    if (from < 0) {
        result.problems.push_back(std::format("「この骨から下だけ」の骨「{}」がモデルにありません (全身にします)", fromBone));
        return result;
    }
    std::vector<int> keep;
    for (size_t k = 0; k < result.parts.size(); ++k) {
        if (IsDescendant(s, result.parts[k].bone, from)) keep.push_back(static_cast<int>(k));
    }
    if (keep.empty()) {
        result.problems.push_back(std::format("骨「{}」の下に体がありません (全身にします)", fromBone));
        return result;
    }
    const int anchorBone = NearestChosenAncestor(s, from, chosen);
    if (anchorBone < 0) return result;  // (上に体が無い: 全身と同じ)
    std::vector<PartShape> parts;
    std::vector<int> remap(result.parts.size(), -1);
    PartShape anchor = result.parts[static_cast<size_t>(index[static_cast<size_t>(anchorBone)])];
    anchor.parent = -1;
    anchor.kinematic = true;
    anchor.driven = false;
    remap[static_cast<size_t>(index[static_cast<size_t>(anchorBone)])] = 0;
    parts.push_back(std::move(anchor));
    for (int k : keep) {
        PartShape p = result.parts[static_cast<size_t>(k)];
        p.parent = p.parent >= 0 ? remap[static_cast<size_t>(p.parent)] : -1;
        if (p.parent < 0) p.parent = 0;  // (上の端につなぐ)
        remap[static_cast<size_t>(k)] = static_cast<int>(parts.size());
        parts.push_back(std::move(p));
    }
    result.parts = std::move(parts);
    result.partial = true;
    return result;
}

}  // namespace rm::animation_x_physics
