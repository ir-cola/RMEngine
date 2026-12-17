#include "rm_engine/game_ai/runtime/AiRules.h"

#include "base/Json.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::game_ai {

std::optional<AiRules> ReadAiRules(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kRulesKind) {
        if (error) *error = "AI (状態とルール) のファイルではありません";
        return std::nullopt;
    }
    AiRules r;
    reflect::Load(r, *v, unknowns);
    return r;
}

std::string WriteAiRules(const AiRules& r, const reflect::Unknowns* unknowns) {
    AiRules out = r;
    out.kind = kRulesKind;
    return json::Write(reflect::Save(out, unknowns));
}

AiRules SampleAiRules() {
    AiRules r;
    AiState patrol{"見回り", AiAction::Patrol, 0.f};
    AiState chase{"追う", AiAction::Chase, 0.f};
    AiState search{"探す", AiAction::Search, 0.f};
    r.states = {patrol, chase, search};
    r.rules = {
        {"", "見えている", "追う"},
        {"追う", "!見えている", "探す"},
        {"探す", "着いた || !気づいている", "見回り"},
    };
    return r;
}

int CompiledAiRules::FindState(std::string_view name) const {
    for (size_t i = 0; i < states.size(); ++i) {
        if (states[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

CompiledAiRules CompileAiRules(const AiRules& src) {
    CompiledAiRules c;
    c.values = src.values;
    c.states = src.states;
    c.initial = c.states.empty() ? -1 : src.initial.empty() ? 0 : std::max(c.FindState(src.initial), 0);
    auto known = [&](const std::string& name) {
        return IsBuiltinName(name) || std::any_of(c.values.begin(), c.values.end(), [&](const AiValue& v) { return v.name == name; });
    };
    c.rules.reserve(src.rules.size());
    for (const AiRule& r : src.rules) {
        CompiledAiRule cr;
        cr.from = r.from.empty() ? -1 : c.FindState(r.from);
        cr.to = c.FindState(r.to);
        cr.condition = animation::Condition::Parse(r.condition);
        if (!cr.condition.ok()) {
            cr.problem = std::format("条件の {} 文字目: {}", cr.condition.column(), cr.condition.error());
        } else if (!r.from.empty() && cr.from < 0) {
            cr.problem = std::format("元の状態「{}」がありません", r.from);
        } else if (cr.to < 0) {
            cr.problem = r.to.empty() ? std::string("先の状態がありません") : std::format("先の状態「{}」がありません", r.to);
        } else {
            for (const std::string& name : cr.condition.names()) {
                if (!known(name)) {
                    cr.problem = std::format("「{}」という値はありません (0 として調べます)", name);
                    break;
                }
            }
        }
        // (知らない名前だけなら当たることはある: 0 として調べる。式の間違い・無い状態は当たらない)
        cr.broken = !cr.condition.ok() || (!r.from.empty() && cr.from < 0) || cr.to < 0;
        c.rules.push_back(std::move(cr));
    }
    return c;
}

void SeedValues(Board& b, const CompiledAiRules& r) {
    for (const AiValue& v : r.values) {
        if (v.name.empty() || IsBuiltinName(v.name) || FindValue(b, v.name)) continue;
        b.values.emplace_back(v.name, v.type == AiValueType::Bool ? (v.value != 0 ? 1.f : 0.f) : v.value);
    }
}

int StepAiRules(const CompiledAiRules& r, const Board& b, Vec3 self, int* rule, std::vector<AiRuleCheck>* checks) {
    if (checks) checks->assign(r.rules.size(), AiRuleCheck::Below);
    if (rule) *rule = -1;
    const auto lookup = [&](std::string_view name) { return BoardValue(b, self, name); };
    for (size_t i = 0; i < r.rules.size(); ++i) {
        const CompiledAiRule& cr = r.rules[i];
        AiRuleCheck check;
        if (cr.broken) {
            check = AiRuleCheck::Broken;
        } else if (cr.from >= 0 && cr.from != b.state) {
            check = AiRuleCheck::NotHere;
        } else if (!cr.condition.Test(lookup)) {
            check = AiRuleCheck::False;
        } else {
            if (checks) (*checks)[i] = AiRuleCheck::Chosen;
            if (rule) *rule = static_cast<int>(i);
            return cr.to == b.state ? -1 : cr.to;
        }
        if (checks) (*checks)[i] = check;
    }
    return -1;
}

void EnterState(Board& b, int state) {
    b.state = state;
    b.stateTime = 0;
    b.arrived = false;
}

int NextPatrolPoint(int count, int current, int& dir, bool closed) {
    if (count <= 1) return 0;
    if (dir == 0) dir = 1;
    if (closed) return ((current + dir) % count + count) % count;
    int next = current + dir;
    if (next < 0 || next >= count) {
        dir = -dir;
        next = current + dir;
    }
    return std::clamp(next, 0, count - 1);
}

uint32_t WanderSeed(int entity, uint32_t count) {
    // (小さな混ぜ方: 同じ物・同じ回は同じ種)
    uint32_t h = static_cast<uint32_t>(entity) * 0x9E3779B1u ^ (count + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

bool AttackDue(float& clock, float interval, float dt, bool inRange) {
    clock = std::max(0.f, clock - std::max(0.f, dt));
    if (!inRange || clock > 1e-4f) return false;  // (小数の足し引きの誤差で 1 刻み遅れない)
    clock = std::max(0.f, interval);
    return true;
}

Vec3 FleePoint(Vec3 self, Vec3 threat, float distance, bool flat, Vec3 fallback) {
    Vec3 d{self.x - threat.x, flat ? self.y - threat.y : 0.f, flat ? 0.f : self.z - threat.z};
    float l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (l < 1e-4f) {
        d = {fallback.x, flat ? fallback.y : 0.f, flat ? 0.f : fallback.z};
        l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (l < 1e-4f) d = {1, 0, 0}, l = 1;
    }
    const float k = std::max(0.f, distance) / l;
    return {threat.x + d.x * k, flat ? threat.y + d.y * k : self.y, flat ? 0.f : threat.z + d.z * k};
}

}  // namespace rm::game_ai
