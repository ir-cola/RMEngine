#include "rm_engine/game_ai/editor/AiTab.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Shell.h"
#include "rm_engine/game_ai/runtime/AiRules.h"
#include "rm_engine/game_ai/runtime/AiWorld.h"
#include "rm_engine/game_ai/runtime/Components.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace rm::game_ai {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;

constexpr float kPad = 8, kRow = 26, kNote = 16, kHead = 26, kIcon = 24;

uint64_t MergeOf(std::string_view key) { return editor::AssetContentCommand::MergeKey(key); }

template <class T>
const T* PartOf(const game_production::Scene& scene, int id) {
    const game_production::SceneEntity* e = scene.Find(id);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

// `ref` のルール (エディターが今持っているコピー) を変えて、履歴に積む (1 つの欄に打つ間は 1 件)。
void EditRules(editor::SoftwareHost& host, const AssetRef& ref, const std::string& label, uint64_t merge, const std::function<void(AiRules&)>& change) {
    const auto bytes = host.AssetContent(ref);
    if (!bytes) return;
    reflect::Unknowns unknowns;
    auto r = ReadAiRules(*bytes, nullptr, &unknowns);
    if (!r) return;
    change(*r);
    std::string after = WriteAiRules(*r, &unknowns);
    if (after == *bytes) return;
    host.History().Push(std::make_unique<editor::AssetContentCommand>(host, ref, *bytes, std::move(after), label, merge), false);
}

// 状態 `i` の名前を `from` から今の名前に変えた (欄を確定したときに 1 回): ルールの元と先・最初の状態も書き換える。
// 前か今の名前が空、またはほかの状態と同じ名前なら書き換えない。
void RenameStateRefs(AiRules& a, size_t i, const std::string& from) {
    if (i >= a.states.size()) return;
    const std::string to = a.states[i].name;
    if (from.empty() || to.empty() || from == to) return;
    for (size_t k = 0; k < a.states.size(); ++k) {
        if (k != i && (a.states[k].name == to || a.states[k].name == from)) return;
    }
    for (AiRule& r : a.rules) {
        if (r.from == from) r.from = to;
        if (r.to == from) r.to = to;
    }
    if (a.initial == from) a.initial = to;
}

void Note(ui::Context& c, const ui::Rect& r, const std::wstring& text, ui::Color color = theme::TextDim, float size = 13) {
    ui::TextStyle ts;
    ts.wrap = true;
    ts.size = size;
    ts.color = color;
    ts.v = ui::VAlign::Top;
    c.P().Text(r, text, ts);
}

void Label(ui::Context& c, const ui::Rect& r, std::wstring_view text, ui::Color color = theme::Text, bool bold = false, float size = 13) {
    ui::TextStyle ts;
    ts.size = size;
    ts.bold = bold;
    ts.color = color;
    ts.v = ui::VAlign::Center;
    c.P().Text(r, text, ts);
}

std::wstring CheckText(AiRuleCheck check) {
    switch (check) {
        case AiRuleCheck::Chosen: return Tr(L"✓ これで決まった");
        case AiRuleCheck::False: return Tr(L"✗ 条件が偽");
        case AiRuleCheck::NotHere: return Tr(L"― 元が今の状態ではない");
        case AiRuleCheck::Below: return Tr(L"― 上の行で決まった");
        case AiRuleCheck::Broken: return Tr(L"✗ 当たらない");
    }
    return {};
}

class AiTab final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const ui::Rect& r, game_production::SceneViewHost& host) override {
        CommitRenames(c, host);
        if (r.w < 60 || r.h < 60) return;
        int entity = 0;
        const AiBrain* brain = nullptr;
        for (const int id : host.selection) {
            if ((brain = PartOf<AiBrain>(host.scene, id)) != nullptr) {
                entity = id;
                break;
            }
        }
        if (!brain) {
            Note(c, r.Inset(24),
                 Tr(L"部品「AI」を付けたエンティティを選ぶと、その状態とルール (.rmai) をここで作れます。ルールは上から調べられ、元が合って条件が真の最初の 1 行で状態が決まります。気づくには部品「目と耳」、動くには「ナビの動く者」も付けます。"));
            return;
        }
        if (brain->rules.Empty()) {
            const ui::Rect box = r.Inset(24);
            Note(c, {box.x, box.y, box.w, 60}, Tr(L"この AI には、まだ状態とルールがありません。作ると Assets/AI に入り (見回り → 見えたら追う → 見失ったら探す の見本)、ここで変えられます。"));
            if (w::Button(c, "ai_tab.create", {box.x, box.y + 70, 220, 30}, Tr(L"状態とルールを作る"), w::ButtonKind::Primary)) Create(host, entity);
            return;
        }
        if (brain->rules != ref_) {
            ref_ = brain->rules;
            bytes_.clear();
            rules_.reset();
            texts_.clear();
        }
        Load(host);
        if (!rules_) {
            Note(c, r.Inset(24), TrF(L"状態とルールのファイルを読めません: {}", Utf8ToWide(loadError_)));
            return;
        }
        const AiRules& data = *rules_;
        // Play 中の AI (無い: null)。値を試すときだけ書く (Play のコピーの黒板。ファイルは変えない)。
        const AiWorld* world = host.playing ? FindAiWorld(host.scene) : nullptr;
        const AiWorld::Agent* agent = world ? world->Find(entity) : nullptr;
        const bool live = agent && agent->rules && agent->board.state >= 0;

        const ui::Rect top{r.x + kPad, r.y + kPad, r.w - 2 * kPad, kHead};
        Label(c, {top.x, top.y, top.w * 0.4f, top.h}, host.host.AssetFile(ref_).filename().wstring(), theme::Text, true);
        std::wstring now;
        if (live) {
            const auto& states = agent->rules->states;
            const std::string name = static_cast<size_t>(agent->board.state) < states.size() ? states[static_cast<size_t>(agent->board.state)].name : std::string();
            now = TrF(L"今: {} ・ {:.1f} 秒 ・ ルール {}", Utf8ToWide(name), agent->board.stateTime, agent->rule >= 0 ? std::to_wstring(agent->rule + 1) : L"-");
        } else {
            now = host.playing ? Tr(L"Play 中: この AI はまだ動いていません") : Tr(L"Play すると、今の状態と当たった行が光ります");
        }
        Label(c, {top.x + top.w * 0.4f, top.y, top.w * 0.6f, top.h}, now, live ? theme::Accent : theme::TextDim);

        const ui::Rect view{r.x, top.Bottom() + 4, r.w, r.Bottom() - top.Bottom() - 4};
        const float off = w::BeginScroll(c, "ai_tab.scroll", view, content_);
        const float start = view.y + kPad - off;
        float y = start;
        const float x = r.x + kPad, wdt = r.w - 2 * kPad - 10;
        y = DrawValues(c, host, data, live ? agent : nullptr, x, y, wdt);
        if (live) y = DrawBoard(c, *agent, x, y + 6, wdt);
        y = DrawRules(c, host, data, live ? agent : nullptr, x, y + 10, wdt);
        y = DrawStates(c, host, data, live ? agent : nullptr, x, y + 10, wdt);
        content_ = y - start + 2 * kPad;
        w::EndScroll(c, "ai_tab.scroll", view, content_);
        if (live) c.RequestAnimation();
    }

private:
    void Load(game_production::SceneViewHost& host) {
        const auto bytes = host.host.AssetContent(ref_);
        if (!bytes) {
            rules_.reset();
            loadError_ = editor::TrU8("ファイルが見つかりません");
            return;
        }
        if (rules_ && *bytes == bytes_) return;
        bytes_ = *bytes;
        std::string err;
        auto r = ReadAiRules(*bytes, &err);
        if (!r) {
            rules_.reset();
            loadError_ = err;
            return;
        }
        compiled_ = CompileAiRules(*r);
        rules_ = std::make_shared<const AiRules>(std::move(*r));
    }

    void Edit(game_production::SceneViewHost& host, const std::string& label, uint64_t merge, const std::function<void(AiRules&)>& change) {
        EditRules(host.host, ref_, label, merge, change);
    }

    std::string& Text(const std::string& id) { return texts_[id]; }

    // 名前を打っている状態の欄: どのファイルの何番か、打ち始めの名前、Undo のまとめの番号。
    struct Rename {
        AssetRef ref;
        size_t index = 0;
        std::string from;
        uint64_t merge = 0;
    };
    // 状態の名前の欄。打つ間は名前だけ変え、ルールの元と先は確定したとき (Enter・欄を出る) に 1 回だけ (CommitRenames)。
    bool NameField(ui::Context& c, const ui::Rect& r, std::string& name, const Rename& start) {
        const ui::Id fid = c.MakeId("name");
        const bool enter = c.Focused() == fid && c.KeyPressed(ui::Key::Enter);
        const bool changed = w::TextField(c, "name", r, name, Tr(L"名前"));
        if (c.Focused() == fid) renames_.try_emplace(fid, start);
        if (enter) {
            c.ClearFocus();
            c.RequestRedraw();
        }
        return changed;
    }
    void CommitRenames(ui::Context& c, game_production::SceneViewHost& host) {
        for (auto it = renames_.begin(); it != renames_.end();) {
            if (c.Focused() == it->first) {
                ++it;
                continue;
            }
            const Rename n = std::move(it->second);
            it = renames_.erase(it);
            EditRules(host.host, n.ref, "状態の名前", n.merge, [n](AiRules& a) { RenameStateRefs(a, n.index, n.from); });
        }
    }

    bool Heading(ui::Context& c, std::string_view id, float x, float y, float wdt, std::wstring_view title, std::wstring_view add) {
        Label(c, {x, y, wdt - 160, kHead}, title, theme::Text, true);
        w::Separator(c, x, y + kHead + 2, wdt);
        return !add.empty() && w::Button(c, id, {x + wdt - 150, y, 150, kHead - 2}, add);
    }

    // ↑ ↓ × (並びの `pick(a)` の i 番目)。
    template <class Pick>
    void MoveButtons(ui::Context& c, game_production::SceneViewHost& host, float cx, float y, size_t i, size_t count, Pick pick, const char* what) {
        if (w::IconButton(c, "up", {cx, y + 1, kIcon, kIcon}, w::Icon::ChevronUp, i > 0)) {
            Edit(host, std::format("{}を上へ", what), 0, [i, pick](AiRules& a) {
                auto& list = pick(a);
                if (i > 0 && i < list.size()) std::swap(list[i - 1], list[i]);
            });
        }
        if (w::IconButton(c, "down", {cx + kIcon + 2, y + 1, kIcon, kIcon}, w::Icon::ChevronDown, i + 1 < count)) {
            Edit(host, std::format("{}を下へ", what), 0, [i, pick](AiRules& a) {
                auto& list = pick(a);
                if (i + 1 < list.size()) std::swap(list[i], list[i + 1]);
            });
        }
        if (w::IconButton(c, "remove", {cx + 2 * (kIcon + 2), y + 1, kIcon, kIcon}, w::Icon::Close)) {
            Edit(host, std::format("{}を消す", what), 0, [i, pick](AiRules& a) {
                auto& list = pick(a);
                if (i < list.size()) list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
            });
        }
    }

    // --- 値 (自分で足す黒板の値) ---
    float DrawValues(ui::Context& c, game_production::SceneViewHost& host, const AiRules& data, const AiWorld::Agent* agent, float x, float y, float wdt) {
        if (Heading(c, "ai_tab.add_value", x, y, wdt, Tr(L"値 (自分で足す)"), Tr(L"＋ 値"))) {
            Edit(host, "値を足す", 0, [](AiRules& a) {
                std::string name = "value";
                for (int n = 1; std::any_of(a.values.begin(), a.values.end(), [&](const AiValue& v) { return v.name == name; }); ++n) name = std::format("value{}", n);
                a.values.push_back({name, AiValueType::Number, 0});
            });
        }
        y += kHead + 8;
        const std::wstring types[] = {Tr(L"数"), Tr(L"真偽")};
        const std::wstring_view typeLabels[] = {types[0], types[1]};
        for (size_t i = 0; i < data.values.size(); ++i) {
            const AiValue& v = data.values[i];
            c.PushId(static_cast<uint64_t>(i));
            const float nameW = std::floor(wdt * 0.26f), typeW = 120;
            std::string name = v.name;
            if (w::TextField(c, "name", {x, y, nameW, kRow}, name, Tr(L"名前"))) {
                Edit(host, "値の名前", MergeOf(std::format("v{}/name", i)), [i, name](AiRules& a) {
                    if (i < a.values.size()) a.values[i].name = name;
                });
            }
            const int pick = w::Segmented(c, "type", {x + nameW + 6, y, typeW, kRow}, typeLabels, static_cast<int>(v.type));
            if (pick >= 0 && pick != static_cast<int>(v.type)) {
                Edit(host, "値の種類", 0, [i, pick](AiRules& a) {
                    if (i < a.values.size()) a.values[i].type = static_cast<AiValueType>(pick);
                });
            }
            float vx = x + nameW + typeW + 12;
            Label(c, {vx, y, 34, kRow}, Tr(L"初め"), theme::TextDim);
            float start = v.value;
            if (w::NumberField(c, "start", {vx + 34, y, 60, kRow}, start, -1e6f, 1e6f, Text(std::format("vs{}", i)))) {
                Edit(host, "値の初め", MergeOf(std::format("v{}/start", i)), [i, start](AiRules& a) {
                    if (i < a.values.size()) a.values[i].value = start;
                });
            }
            vx += 100;
            if (agent) {
                // Play 中: 今の値 (変えて試す。Play のコピーの黒板だけ)。
                Label(c, {vx, y, 22, kRow}, Tr(L"今"), theme::Accent);
                const float* cur = FindValue(agent->board, v.name);
                Board& board = const_cast<AiWorld::Agent*>(agent)->board;  // (Play のコピー: ■ で捨てる。アニメーションの「今」と同じ)
                if (v.type == AiValueType::Bool) {
                    bool on = cur && *cur != 0;
                    if (w::Checkbox(c, "now", {vx + 24, y, 64, kRow}, on, {})) SetBoardValue(board, v.name, on ? 1.f : 0.f);
                } else {
                    float now = cur ? *cur : 0.f;
                    if (w::NumberField(c, "now", {vx + 24, y, 64, kRow}, now, -1e6f, 1e6f, Text(std::format("vn{}", i)))) SetBoardValue(board, v.name, now);
                }
            }
            const bool bad = !v.name.empty() && IsBuiltinName(v.name);
            if (bad) Label(c, {vx + 100, y, wdt - (vx + 100 - x) - kIcon - 4, kRow}, Tr(L"決まった名前と同じです (使えません)"), theme::Warn, false, 11);
            if (w::IconButton(c, "remove", {x + wdt - kIcon, y + 1, kIcon, kIcon}, w::Icon::Close)) {
                Edit(host, "値を消す", 0, [i](AiRules& a) {
                    if (i < a.values.size()) a.values.erase(a.values.begin() + static_cast<std::ptrdiff_t>(i));
                });
            }
            c.PopId();
            y += kRow + 4;
        }
        if (data.values.empty()) {
            Note(c, {x, y, wdt, kRow}, Tr(L"無くても動きます。決まった名前 (見えている・距離・時間 …) のほかに使う値 (hp など) を足します"), theme::TextFaint, 12);
            y += kRow;
        }
        return y;
    }

    static void SetBoardValue(Board& b, const std::string& name, float value) {
        if (name.empty() || IsBuiltinName(name)) return;
        if (float* v = FindValue(b, name)) {
            *v = value;
        } else {
            b.values.emplace_back(name, value);
        }
    }

    // --- 黒板の決まった名前の今 (Play 中) ---
    float DrawBoard(ui::Context& c, const AiWorld::Agent& agent, float x, float y, float wdt) {
        Label(c, {x, y, wdt, kRow}, Tr(L"黒板 (今)"), theme::Text, true);
        y += kRow;
        const char* names[] = {"見えている", "聞こえた", "気づいている", "知らされた", "相手がいる", "距離", "見失って", "時間", "着いた"};
        std::wstring line;
        for (const char* n : names) {
            const auto v = BoardValue(agent.board, agent.eye.position, n);
            const double d = v ? *v : 0.0;
            if (!line.empty()) line += L"  ・  ";
            line += Utf8ToWide(n) + L" " + (d >= kNever * 0.5 ? std::wstring(L"-") : std::format(L"{:.1f}", d));
        }
        Note(c, {x, y, wdt, kRow * 2}, line, theme::Accent, 12);
        return y + kRow * 2;
    }

    // --- ルール ---
    float DrawRules(ui::Context& c, game_production::SceneViewHost& host, const AiRules& data, const AiWorld::Agent* agent, float x, float y, float wdt) {
        if (Heading(c, "ai_tab.add_rule", x, y, wdt, Tr(L"ルール (上から調べて、最初に当たった行)"), Tr(L"＋ ルール"))) {
            Edit(host, "ルールを足す", 0, [](AiRules& a) {
                AiRule r;
                r.to = a.states.empty() ? std::string() : a.states.front().name;
                a.rules.push_back(r);
            });
        }
        y += kHead + 8;
        constexpr float kRuleH = kRow + kNote + 4;
        for (size_t i = 0; i < data.rules.size(); ++i) {
            const AiRule& rule = data.rules[i];
            c.PushId(static_cast<uint64_t>(1000 + i));
            const bool checked = agent && i < agent->checks.size();
            const AiRuleCheck check = checked ? agent->checks[i] : AiRuleCheck::Below;
            const bool chosen = checked && agent->rule == static_cast<int>(i) && check == AiRuleCheck::Chosen;
            if (chosen) w::DrawRow(c, {x - 4, y - 2, wdt + 8, kRuleH}, {true, false, true});
            Label(c, {x, y, 30, kRow}, chosen ? L"▶" : std::to_wstring(i + 1), chosen ? theme::Accent : theme::TextDim);
            float cx = x + 32;
            const float tail = 3 * (kIcon + 2) + 8;
            const float rest = wdt - (cx - x) - tail;
            const float fromW = std::floor(rest * 0.2f), toW = std::floor(rest * 0.2f), condW = rest - fromW - toW - 28;
            std::string from = rule.from;
            if (w::TextField(c, "from", {cx, y, fromW, kRow}, from, Tr(L"どこでも"))) {
                Edit(host, "ルールの元", MergeOf(std::format("r{}/from", i)), [i, from](AiRules& a) {
                    if (i < a.rules.size()) a.rules[i].from = from;
                });
            }
            cx += fromW + 4;
            std::string cond = rule.condition;
            if (w::TextField(c, "cond", {cx, y, condW, kRow}, cond, Tr(L"(いつも)"))) {
                Edit(host, "ルールの条件", MergeOf(std::format("r{}/cond", i)), [i, cond](AiRules& a) {
                    if (i < a.rules.size()) a.rules[i].condition = cond;
                });
            }
            cx += condW + 2;
            Label(c, {cx, y, 18, kRow}, L"→", theme::TextDim);
            cx += 20;
            std::string to = rule.to;
            if (w::TextField(c, "to", {cx, y, toW, kRow}, to, Tr(L"先の状態"))) {
                Edit(host, "ルールの先", MergeOf(std::format("r{}/to", i)), [i, to](AiRules& a) {
                    if (i < a.rules.size()) a.rules[i].to = to;
                });
            }
            cx += toW + 8;
            MoveButtons(c, host, cx, y, i, data.rules.size(), [](AiRules& a) -> auto& { return a.rules; }, "ルール");
            // 行の下: 問題 (式の間違い・無い状態・知らない名前) と、Play 中の結果。
            std::wstring note;
            ui::Color color = theme::TextFaint;
            const bool hasProblem = i < compiled_.rules.size() && !compiled_.rules[i].problem.empty();
            if (hasProblem) {
                note = Utf8ToWide(compiled_.rules[i].problem);
                color = compiled_.rules[i].broken ? theme::Danger : theme::Warn;
            }
            if (checked) {
                const std::wstring result = CheckText(check);
                note = note.empty() ? result : result + L" ・ " + note;
                if (!hasProblem) color = chosen ? theme::Accent : theme::TextDim;
            }
            if (!note.empty()) Label(c, {x + 32, y + kRow, wdt - 32, kNote}, note, color, false, 11);
            c.PopId();
            y += kRuleH;
        }
        if (data.rules.empty()) {
            Note(c, {x, y, wdt, kRow * 2}, Tr(L"まだありません。例: 元 = どこでも、条件 = 見えている、先 = 追う。条件の名前: 見えている・聞こえた・気づいている・知らされた・相手がいる・距離・見失って・時間・着いた"));
            y += kRow * 2;
        }
        return y;
    }

    // --- 状態 ---
    float DrawStates(ui::Context& c, game_production::SceneViewHost& host, const AiRules& data, const AiWorld::Agent* agent, float x, float y, float wdt) {
        if (Heading(c, "ai_tab.add_state", x, y, wdt, Tr(L"状態 (▶ の印が最初の状態)"), Tr(L"＋ 状態"))) {
            Edit(host, "状態を足す", 0, [](AiRules& a) {
                std::string name = "State";
                for (int n = 1; std::any_of(a.states.begin(), a.states.end(), [&](const AiState& s) { return s.name == name; }); ++n) name = std::format("State{}", n);
                AiState s;
                s.name = name;
                a.states.push_back(s);
            });
        }
        y += kHead + 8;
        // (並びは AiAction と同じ)
        const std::wstring actions[] = {Tr(L"待つ"), Tr(L"見回り"), Tr(L"追う"), Tr(L"探す"), Tr(L"任せる"), Tr(L"攻撃"), Tr(L"逃げる")};
        const std::wstring_view actionLabels[] = {actions[0], actions[1], actions[2], actions[3], actions[4], actions[5], actions[6]};
        const std::wstring actionTips[] = {Tr(L"待つ: その場で止まる"), Tr(L"見回り: 部品「AI」の「見回る道」の点を順に (道が無ければ、始めにいた所のまわりをうろうろ)"),
                                           Tr(L"追う: 相手 (見えなければ最後に分かった所) へ"), Tr(L"探す: 最後に分かった所へ行き、まわりを見回す"),
                                           Tr(L"スクリプトにまかせる: AI は動かさない (ナビもスクリプトが)"),
                                           Tr(L"攻撃: 届く距離まで近づき、相手を向いて止まり、間の秒ごとに合図 (スクリプトへ AIAttack・アニメーターへトリガー)"),
                                           Tr(L"逃げる: 相手から離れる距離まで離れる")};
        const std::wstring_view actionTipViews[] = {actionTips[0], actionTips[1], actionTips[2], actionTips[3], actionTips[4], actionTips[5], actionTips[6]};
        const int first = data.states.empty() ? -1 : data.initial.empty() ? 0 : [&] {
            for (size_t i = 0; i < data.states.size(); ++i) {
                if (data.states[i].name == data.initial) return static_cast<int>(i);
            }
            return 0;
        }();
        for (size_t i = 0; i < data.states.size(); ++i) {
            const AiState& s = data.states[i];
            c.PushId(static_cast<uint64_t>(5000 + i));
            const bool current = agent && agent->board.state == static_cast<int>(i);
            if (current) w::DrawRow(c, {x - 4, y - 2, wdt + 8, kRow + 4}, {true, false, true});
            float cx = x;
            const bool isFirst = first == static_cast<int>(i);
            if (w::IconToggle(c, "first", {cx, y + 1, kIcon, kIcon}, w::Icon::Play, isFirst, true, Tr(L"最初の状態 (Play の始めにこの状態から)"))) {
                const std::string name = s.name;
                Edit(host, "最初の状態", 0, [name](AiRules& a) { a.initial = name; });
            }
            cx += kIcon + 4;
            const float nameW = std::floor(wdt * 0.18f), actW = std::min(440.f, std::floor(wdt * 0.5f));
            std::string name = s.name;
            const uint64_t nameMerge = MergeOf(std::format("s{}/name", i));
            if (NameField(c, {cx, y, nameW, kRow}, name, {ref_, i, s.name, nameMerge})) {
                Edit(host, "状態の名前", nameMerge, [i, name](AiRules& a) {
                    if (i < a.states.size()) a.states[i].name = name;
                });
            }
            cx += nameW + 4;
            const int act = w::Segmented(c, "action", {cx, y, actW, kRow}, actionLabels, static_cast<int>(s.action), actionTipViews);
            if (act >= 0 && act != static_cast<int>(s.action)) {
                Edit(host, "状態の動き", 0, [i, act](AiRules& a) {
                    if (i < a.states.size()) a.states[i].action = static_cast<AiAction>(act);
                });
            }
            cx += actW + 8;
            if (s.action != AiAction::Wait && s.action != AiAction::Script) {
                Label(c, {cx, y, 34, kRow}, Tr(L"速さ"), theme::TextDim);
                float speed = s.speed;
                if (w::NumberField(c, "speed", {cx + 34, y, 52, kRow}, speed, 0.f, 1000.f, Text(std::format("ss{}", i)))) {
                    Edit(host, "状態の速さ", MergeOf(std::format("s{}/speed", i)), [i, speed](AiRules& a) {
                        if (i < a.states.size()) a.states[i].speed = speed;
                    });
                }
            }
            MoveButtons(c, host, x + wdt - 3 * (kIcon + 2), y, i, data.states.size(), [](AiRules& a) -> auto& { return a.states; }, "状態");
            y += kRow + 4;
            if (s.action == AiAction::Search) {
                // 探す: 見回す半径と点の数。
                float sx = x + kIcon + 4;
                Label(c, {sx, y, 80, kRow}, Tr(L"見回す半径"), theme::TextDim);
                float radius = s.searchRadius;
                if (w::NumberField(c, "radius", {sx + 80, y, 52, kRow}, radius, 0.f, 1000.f, Text(std::format("sr{}", i)))) {
                    Edit(host, "見回す半径", MergeOf(std::format("s{}/radius", i)), [i, radius](AiRules& a) {
                        if (i < a.states.size()) a.states[i].searchRadius = radius;
                    });
                }
                sx += 150;
                Label(c, {sx, y, 90, kRow}, Tr(L"見回す点の数"), theme::TextDim);
                float points = static_cast<float>(s.searchPoints);
                if (w::NumberField(c, "points", {sx + 90, y, 52, kRow}, points, 0.f, 100.f, Text(std::format("sp{}", i)))) {
                    const int n = static_cast<int>(std::lround(points));
                    Edit(host, "見回す点の数", MergeOf(std::format("s{}/points", i)), [i, n](AiRules& a) {
                        if (i < a.states.size()) a.states[i].searchPoints = n;
                    });
                }
                y += kRow + 4;
            }
            if (s.action == AiAction::Attack) {
                // 攻撃: 届く距離・間の秒・アニメのトリガー。
                float sx = x + kIcon + 4;
                Label(c, {sx, y, 64, kRow}, Tr(L"届く距離"), theme::TextDim);
                float range = s.attackRange;
                if (w::NumberField(c, "range", {sx + 64, y, 52, kRow}, range, 0.f, 100000.f, Text(std::format("ar{}", i)))) {
                    Edit(host, "届く距離", MergeOf(std::format("s{}/range", i)), [i, range](AiRules& a) {
                        if (i < a.states.size()) a.states[i].attackRange = range;
                    });
                }
                sx += 126;
                Label(c, {sx, y, 50, kRow}, Tr(L"間の秒"), theme::TextDim);
                float interval = s.attackInterval;
                if (w::NumberField(c, "interval", {sx + 50, y, 52, kRow}, interval, 0.f, 3600.f, Text(std::format("ai{}", i)))) {
                    Edit(host, "間の秒", MergeOf(std::format("s{}/interval", i)), [i, interval](AiRules& a) {
                        if (i < a.states.size()) a.states[i].attackInterval = interval;
                    });
                }
                sx += 112;
                Label(c, {sx, y, 104, kRow}, Tr(L"アニメのトリガー"), theme::TextDim);
                std::string trigger = s.attackTrigger;
                if (w::TextField(c, "trigger", {sx + 104, y, std::max(60.f, x + wdt - (sx + 104)), kRow}, trigger, Tr(L"(入れない)"))) {
                    Edit(host, "アニメのトリガー", MergeOf(std::format("s{}/trigger", i)), [i, trigger](AiRules& a) {
                        if (i < a.states.size()) a.states[i].attackTrigger = trigger;
                    });
                }
                y += kRow + 4;
            } else if (s.action == AiAction::Flee) {
                // 逃げる: 離れる距離。
                const float sx = x + kIcon + 4;
                Label(c, {sx, y, 80, kRow}, Tr(L"離れる距離"), theme::TextDim);
                float away = s.fleeDistance;
                if (w::NumberField(c, "flee", {sx + 80, y, 52, kRow}, away, 0.f, 100000.f, Text(std::format("fd{}", i)))) {
                    Edit(host, "離れる距離", MergeOf(std::format("s{}/flee", i)), [i, away](AiRules& a) {
                        if (i < a.states.size()) a.states[i].fleeDistance = away;
                    });
                }
                y += kRow + 4;
            }
            c.PopId();
        }
        if (data.states.empty()) {
            Note(c, {x, y, wdt, kRow}, Tr(L"まだありません。見回り・追う・探す … を足し、それぞれの動きを選びます"));
            y += kRow;
        }
        return y;
    }

    // 新しいファイル Assets/AI/<エンティティの名前>.rmai (見本) を、部品の「ルール」に入れる (Undo の 1 件。ファイルは残る)。
    void Create(game_production::SceneViewHost& host, int entity) {
        const fs::path dir = host.host.GetProject().AssetsDir() / L"AI";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const game_production::SceneEntity* e = host.scene.Find(entity);
        std::wstring base = Utf8ToWide(e && !e->data.name.empty() ? e->data.name : std::string("AI"));
        for (wchar_t& ch : base) {
            if (ch < 32 || std::wstring_view(L"\\/:*?\"<>|").find(ch) != std::wstring_view::npos) ch = L'_';
        }
        fs::path file;
        for (int n = 1; n < 1000; ++n) {
            file = dir / ((n == 1 ? base : std::format(L"{} {}", base, n)) + Utf8ToWide(kRulesExtension));
            if (!fs::exists(file, ec)) break;
        }
        if (fs::exists(file, ec)) {
            log::Error("AI のルールのファイルを作れません: 同じ名前のファイルが多すぎます ({})", PathToUtf8(file.wstring()));
            return;
        }
        std::string err;
        if (!platform::WriteFileAtomic(file, WriteAiRules(SampleAiRules()), &err)) {
            log::Error("AI のルールのファイルを作れません ({}): {}", PathToUtf8(file.wstring()), err);
            return;
        }
        const AssetRef ref = host.host.AssetOf(file);
        if (ref.Empty()) {
            log::Warn("AI のルールのファイルを作りましたが、アセットとして読めません: {}", PathToUtf8(file.wstring()));
            return;
        }
        const reflect::TypeDesc& type = reflect::TypeOf<AiBrain>();
        for (size_t i = 0; i < type.fields.size(); ++i) {
            if (std::string_view(type.fields[i].name) != "rules") continue;
            host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{i}, json::Value(std::string()), json::Value(ref.guid),
                                                                               host.component(entity, type.name), "AI のルールを作る", 0),
                                     false);
        }
        log::Info("AI のルールのファイルを作りました: {}", PathToUtf8(file.wstring()));
    }

    AssetRef ref_;
    std::string bytes_;
    std::string loadError_;
    std::shared_ptr<const AiRules> rules_;
    CompiledAiRules compiled_;
    std::map<std::string, std::string> texts_;
    std::map<ui::Id, Rename> renames_;
    float content_ = 400;
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateAiTab() { return std::make_unique<AiTab>(); }

}  // namespace rm::game_ai
