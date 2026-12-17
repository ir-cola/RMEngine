#include "rm_engine/achievements/runtime/Achievements.h"

#include <algorithm>
#include <format>
#include <limits>
#include <regex>

namespace rm::achievements {

std::optional<AchievementList> ReadAchievementList(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kListKind) {
        if (error) *error = "実績の一覧のファイルではありません";
        return std::nullopt;
    }
    AchievementList list;
    reflect::Unknowns u;
    reflect::Load(list, *v, &u);
    if (unknowns) *unknowns = std::move(u);
    return list;
}

std::string WriteAchievementList(const AchievementList& list, const reflect::Unknowns* unknowns) {
    AchievementList out = list;
    out.kind = kListKind;
    return json::Write(reflect::Save(out, unknowns));
}

AchievementList SampleAchievementList() {
    AchievementList list;
    list.kind = kListKind;
    Achievement first;
    first.id = "first_clear";
    game_ui::SetTextFor(first.name, "ja", "はじめの一歩");
    game_ui::SetTextFor(first.name, "en", "First Step");
    game_ui::SetTextFor(first.description, "ja", "最初のステージをクリアする");
    game_ui::SetTextFor(first.description, "en", "Clear the first stage");
    list.achievements.push_back(std::move(first));
    Achievement many;
    many.id = "collect_100";
    many.goal = 100;
    game_ui::SetTextFor(many.name, "ja", "集める人");
    game_ui::SetTextFor(many.name, "en", "Collector");
    game_ui::SetTextFor(many.description, "ja", "コインを 100 枚集める");
    game_ui::SetTextFor(many.description, "en", "Collect 100 coins");
    list.achievements.push_back(std::move(many));
    return list;
}

bool ValidAchievementId(std::string_view id) {
    if (id.empty() || id.size() > kIdMaxLength) return false;
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

std::vector<ListProblem> CheckAchievementList(const AchievementList& list) {
    std::vector<ListProblem> out;
    for (size_t i = 0; i < list.achievements.size(); ++i) {
        const Achievement& a = list.achievements[i];
        const int row = static_cast<int>(i);
        if (a.id.empty()) {
            out.push_back({row, "ID が空です"});
        } else if (!ValidAchievementId(a.id)) {
            out.push_back({row, std::format("ID「{}」に使えない文字があるか長すぎます (英数字と _ で {} 文字まで: Steam の API 名と同じ決まり)", a.id, kIdMaxLength)});
        }
        for (size_t j = 0; j < i; ++j) {
            if (!a.id.empty() && list.achievements[j].id == a.id) {
                out.push_back({row, std::format("ID「{}」が {} 行目と同じです", a.id, j + 1)});
                break;
            }
        }
        if (a.goal < 0 || a.goal > kGoalMax) out.push_back({row, std::format("目標は 0〜{} にしてください", kGoalMax)});
    }
    return out;
}

const Achievement* FindAchievement(const AchievementList& list, std::string_view id) {
    for (const Achievement& a : list.achievements) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

std::vector<std::string> AchievementIdsInSource(std::string_view source) {
    static const std::regex kCall(R"re(Achievements\s*::\s*(?:Unlock|SetProgress|AddProgress|IsUnlocked|GetProgress|Goal|Clear)\s*\(\s*"([^"\\]*)")re");
    std::vector<std::string> out;
    const std::string text(source);
    for (auto it = std::sregex_iterator(text.begin(), text.end(), kCall); it != std::sregex_iterator(); ++it) {
        std::string id = (*it)[1].str();
        if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(std::move(id));
    }
    return out;
}

std::vector<std::string> ExportProblems(const AchievementList& list, const std::vector<std::string>& sources) {
    std::vector<std::string> out;
    for (const ListProblem& p : CheckAchievementList(list)) out.push_back(std::format("実績の一覧の {} 行目: {}", p.row + 1, p.text));
    std::vector<std::string> told;
    for (const std::string& src : sources) {
        for (const std::string& id : AchievementIdsInSource(src)) {
            if (FindAchievement(list, id) || std::find(told.begin(), told.end(), id) != told.end()) continue;
            told.push_back(id);
            out.push_back(std::format("スクリプトが使う実績の ID「{}」が一覧にありません", id));
        }
    }
    return out;
}

bool IsUnlocked(const AchievementState& state, std::string_view id) { return state.unlocked.find(std::string(id)) != state.unlocked.end(); }

int ProgressOf(const AchievementState& state, const Achievement& a) {
    const bool done = IsUnlocked(state, a.id);
    if (a.goal <= 0) return done ? 1 : 0;
    if (done) return a.goal;
    const auto it = state.progress.find(a.id);
    return it == state.progress.end() ? 0 : std::clamp(it->second, 0, a.goal);
}

namespace {

// 取ったことにする (もう取っていれば何もしない)。
void Take(AchievementState& state, const Achievement& a, int64_t now, AchievementStep& step) {
    if (IsUnlocked(state, a.id)) return;
    state.unlocked[a.id] = now;
    if (a.goal > 0) state.progress[a.id] = a.goal;
    step.changed = true;
    step.unlockedNow = true;
}

int SaturatingAdd(int a, int b) {
    const int64_t s = static_cast<int64_t>(a) + b;
    return static_cast<int>(std::clamp<int64_t>(s, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

}  // namespace

AchievementStep Unlock(AchievementState& state, const AchievementList& list, std::string_view id, int64_t now) {
    AchievementStep step;
    const Achievement* a = FindAchievement(list, id);
    if (!a) return step;
    step.known = true;
    Take(state, *a, now, step);
    step.progress = ProgressOf(state, *a);
    return step;
}

AchievementStep SetProgress(AchievementState& state, const AchievementList& list, std::string_view id, int value, int64_t now) {
    AchievementStep step;
    const Achievement* a = FindAchievement(list, id);
    if (!a) return step;
    step.known = true;
    if (a->goal <= 0) {
        if (value >= 1) Take(state, *a, now, step);
    } else if (!IsUnlocked(state, a->id)) {
        const int v = std::clamp(value, 0, a->goal);
        const auto it = state.progress.find(a->id);
        const int before = it == state.progress.end() ? 0 : it->second;
        if (v != before) {  // (0 のままなら記録を作らない)
            state.progress[a->id] = v;
            step.changed = true;
        }
        if (v >= a->goal) Take(state, *a, now, step);
    }
    step.progress = ProgressOf(state, *a);
    return step;
}

AchievementStep AddProgress(AchievementState& state, const AchievementList& list, std::string_view id, int delta, int64_t now) {
    const Achievement* a = FindAchievement(list, id);
    if (!a) return {};
    return SetProgress(state, list, id, SaturatingAdd(ProgressOf(state, *a), delta), now);
}

bool ClearAchievement(AchievementState& state, std::string_view id) {
    const std::string key(id);
    const bool a = state.unlocked.erase(key) > 0;
    const bool b = state.progress.erase(key) > 0;
    return a || b;
}

bool ClearAllAchievements(AchievementState& state) {
    const bool any = !state.unlocked.empty() || !state.progress.empty();
    state.unlocked.clear();
    state.progress.clear();
    return any;
}

std::optional<AchievementState> ReadAchievementState(std::string_view bytes, std::string* error) {
    json::ParseError pe;
    auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kStateKind) {
        if (error) *error = "実績の記録のファイルではありません";
        return std::nullopt;
    }
    AchievementState s;
    for (const auto& [id, when] : v->Get("unlocked").Members()) {
        if (when.IsNumber()) s.unlocked[id] = when.AsInt();
    }
    for (const auto& [id, n] : v->Get("progress").Members()) {
        if (n.IsNumber()) s.progress[id] = static_cast<int>(std::clamp<int64_t>(n.AsInt(), 0, kGoalMax));
    }
    v->Erase("unlocked");
    v->Erase("progress");
    s.rest = std::move(*v);
    return s;
}

std::string WriteAchievementState(const AchievementState& state) {
    json::Value doc = state.rest.IsObject() ? state.rest : json::Value::MakeObject();
    doc.Set("kind", kStateKind);
    if (!doc.Find("format")) doc.Set("format", 1);
    json::Value unlocked = json::Value::MakeObject();
    for (const auto& [id, when] : state.unlocked) unlocked.Set(id, when);
    json::Value progress = json::Value::MakeObject();
    for (const auto& [id, n] : state.progress) progress.Set(id, n);
    doc.Set("unlocked", std::move(unlocked));
    doc.Set("progress", std::move(progress));
    return json::Write(doc);
}

}  // namespace rm::achievements
