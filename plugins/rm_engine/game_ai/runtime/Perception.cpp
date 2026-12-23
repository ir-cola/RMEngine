#include "rm_engine/game_ai/runtime/Perception.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace rm::game_ai {

namespace {

Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
Vec3 Normalize(Vec3 a) {
    const float l = Length(a);
    return l > 1e-6f ? Mul(a, 1.f / l) : Vec3{0, 0, 0};
}
// `v` を `axis` (長さ 1) のまわりに `radians` 回す (ロドリゲスの式)。
Vec3 RotateAround(Vec3 v, Vec3 axis, float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    return Add(Add(Mul(v, c), Mul(Cross(axis, v), s)), Mul(axis, Dot(axis, v) * (1.f - c)));
}

// 黒板の決まった名前 (日本語と英語)。
enum class Builtin { Seen, Heard, Aware, Alerted, HasTarget, Distance, LostFor, Time, Arrived };
struct BuiltinName {
    std::string_view ja, en;
    Builtin what;
};
constexpr std::array<BuiltinName, 9> kBuiltins{{
    {"見えている", "seen", Builtin::Seen},
    {"聞こえた", "heard", Builtin::Heard},
    {"気づいている", "aware", Builtin::Aware},
    {"知らされた", "alerted", Builtin::Alerted},
    {"相手がいる", "hasTarget", Builtin::HasTarget},
    {"距離", "distance", Builtin::Distance},
    {"見失って", "lostFor", Builtin::LostFor},
    {"時間", "time", Builtin::Time},
    {"着いた", "arrived", Builtin::Arrived},
}};

const BuiltinName* FindBuiltin(std::string_view name) {
    for (const BuiltinName& b : kBuiltins) {
        if (name == b.ja || name == b.en) return &b;
    }
    return nullptr;
}

}  // namespace

bool InSight(Vec3 eye, Vec3 forward, Vec3 point, float range, float angleDegrees) {
    const Vec3 to = Sub(point, eye);
    const float d = Length(to);
    if (d > std::max(0.f, range)) return false;
    if (angleDegrees >= 360.f || d < 1e-5f) return true;
    const Vec3 f = Normalize(forward);
    if (Length(f) < 0.5f) return true;
    const float half = std::clamp(angleDegrees, 0.f, 360.f) * 0.5f * std::numbers::pi_v<float> / 180.f;
    return Dot(f, Mul(to, 1.f / d)) >= std::cos(half) - 1e-5f;
}

std::vector<Vec3> SightArc(Vec3 eye, Vec3 forward, Vec3 up, float range, float angleDegrees, int segments) {
    std::vector<Vec3> out;
    segments = std::max(segments, 2);
    Vec3 axis = Normalize(up);
    if (Length(axis) < 0.5f) axis = {0, 1, 0};
    // 前を上の向きに直交する面へ落とす (上を向いた目でも扇は水平に)。
    Vec3 f = Normalize(Sub(forward, Mul(axis, Dot(forward, axis))));
    if (Length(f) < 0.5f) f = Normalize(Cross(axis, Length(Cross(axis, {1, 0, 0})) > 0.1f ? Vec3{1, 0, 0} : Vec3{0, 0, 1}));
    const float total = std::clamp(angleDegrees, 0.f, 360.f) * std::numbers::pi_v<float> / 180.f;
    for (int i = 0; i <= segments; ++i) {
        const float a = total * 0.5f - total * static_cast<float>(i) / static_cast<float>(segments);
        out.push_back(Add(eye, Mul(RotateAround(f, axis, a), range)));
    }
    return out;
}

bool Hears(Vec3 ear, Vec3 noise, float hearing, float loudness) {
    const float reach = std::max(0.f, hearing) * std::max(0.f, loudness);
    return reach > 0 && Length(Sub(noise, ear)) <= reach;
}

BoardChange StepBoard(Board& b, const SenseInput& in, const SenseParams& p, float dt) {
    BoardChange change;
    const bool wasAware = b.aware, wasSeen = b.seen;
    dt = std::max(0.f, dt);
    auto age = [dt](float& t) { t = t >= kNever ? kNever : std::min(kNever, t + dt); };
    age(b.sinceSeen), age(b.sinceHeard), age(b.sinceAlerted);
    b.stateTime += dt;
    // 相手が消えた (エンティティが無い・有効でない): 見えなくする。分かっている所はそのまま (そこを探しに行ける)。
    if (b.target != 0 && !in.targetNow) b.seen = false;
    if (in.checked) {
        if (in.seen != 0) {
            b.target = in.seen;
            b.seen = true;
            b.known = in.seenAt;
        } else {
            b.seen = false;
        }
    }
    if (b.seen) {
        b.sinceSeen = 0;
        if (in.targetNow) b.known = *in.targetNow;
    }
    if (in.heard) {
        b.sinceHeard = 0;
        b.heardAt = in.heardAt;
        // 気づくタグの物の音: 見えていなければ、その物を相手にして、音の所を分かっている所に。
        if (in.heardMaker != 0 && !b.seen) {
            b.target = in.heardMaker;
            b.known = in.heardAt;
        } else if (!b.seen && b.target == 0) {
            b.known = in.heardAt;  // (物の音: 相手はいないが、その所を探しに行ける)
        }
    }
    const float memory = std::max(0.f, p.memory);
    b.heard = b.sinceHeard <= memory;
    b.alerted = b.sinceAlerted <= memory;
    b.aware = b.seen || b.sinceSeen <= memory || b.heard || b.alerted;
    if (!b.aware) b.target = 0;
    change.noticed = !wasAware && b.aware;
    change.lost = wasAware && !b.aware;
    change.sawNow = !wasSeen && b.seen;
    return change;
}

void Alert(Board& b, int target, Vec3 at) {
    b.sinceAlerted = 0;
    b.alertedAt = at;
    b.alerted = true;
    if (!b.seen) {
        if (target != 0) b.target = target;
        b.known = at;
    }
}

std::vector<int> AlertReceivers(std::span<const Mate> mates, int self, std::string_view team, Vec3 from, float range, bool flat) {
    std::vector<int> out;
    if (team.empty() || range <= 0) return out;
    for (const Mate& m : mates) {
        if (m.entity == self || m.team != team || m.flat != flat) continue;
        const float x = m.at.x - from.x, y = m.at.y - from.y, z = m.at.z - from.z;
        if (x * x + y * y + z * z <= range * range) out.push_back(m.entity);
    }
    return out;
}

std::optional<double> BoardValue(const Board& b, Vec3 self, std::string_view name) {
    if (const BuiltinName* n = FindBuiltin(name)) {
        switch (n->what) {
        case Builtin::Seen: return b.seen ? 1.0 : 0.0;
        case Builtin::Heard: return b.heard ? 1.0 : 0.0;
        case Builtin::Aware: return b.aware ? 1.0 : 0.0;
        case Builtin::Alerted: return b.alerted ? 1.0 : 0.0;
        case Builtin::HasTarget: return b.target != 0 ? 1.0 : 0.0;
        case Builtin::Distance: return b.aware ? static_cast<double>(Length(Sub(b.known, self))) : static_cast<double>(kNever);
        case Builtin::LostFor: return static_cast<double>(b.sinceSeen);
        case Builtin::Time: return static_cast<double>(b.stateTime);
        case Builtin::Arrived: return b.arrived ? 1.0 : 0.0;
        }
    }
    if (const float* v = FindValue(b, name)) return static_cast<double>(*v);
    return std::nullopt;
}

float* FindValue(Board& b, std::string_view name) {
    for (auto& [n, v] : b.values) {
        if (n == name) return &v;
    }
    return nullptr;
}
const float* FindValue(const Board& b, std::string_view name) {
    for (const auto& [n, v] : b.values) {
        if (n == name) return &v;
    }
    return nullptr;
}

bool IsBuiltinName(std::string_view name) { return FindBuiltin(name) != nullptr; }

int ChooseTarget(std::span<const Candidate> visible, int current) {
    int best = 0;
    float bestDistance = 0;
    for (const Candidate& c : visible) {
        if (c.entity == current && current != 0) return current;
        if (best == 0 || c.distance < bestDistance) best = c.entity, bestDistance = c.distance;
    }
    return best;
}

bool CheckDue(float& clock, float interval, float dt) {
    if (interval <= 0) return true;
    clock -= dt;
    if (clock > 1e-6f) return false;
    clock += interval;
    if (clock <= 0) clock = interval;  // (長く止まっていた: 溜めずに次から)
    return true;
}

float FirstCheck(int entity, float interval) {
    if (interval <= 0) return 0;
    // 黄金比でずらす (番号が続いていても、番がばらける)。
    const double f = std::fmod(static_cast<double>(entity) * 0.6180339887498949, 1.0);
    return static_cast<float>(f) * interval;
}

}  // namespace rm::game_ai
