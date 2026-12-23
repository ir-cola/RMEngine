#include "rm_engine/game_dialog/runtime/DialogService.h"

#include "rm_engine/game_dialog/runtime/DialogBox.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiService.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::game_dialog {

namespace {

using game_production::Scene;
using game_production::ScriptWorld;

template <class T>
T* Part(Scene& s, int id) {
    game_production::SceneEntity* e = id > 0 ? s.Find(id) : nullptr;
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

int Id(const EntityRef& r) { return r.id > 0 && r.id <= 0x7fffffffu ? static_cast<int>(r.id) : 0; }

void SetActive(Scene& s, int id, bool on) {
    if (game_production::SceneEntity* e = id > 0 ? s.Find(id) : nullptr) e->data.active = on;
}

// 文字 (UI) に文を入れる (表のキーは外す: 会話が文を決めた)。
void SetText(Scene& s, int id, const std::string& text, int visible = -1) {
    if (game_ui::UiText* t = Part<game_ui::UiText>(s, id)) {
        t->text = text;
        t->key.clear();
        t->visible = visible;
    }
}

// ボタンの文字 (同じエンティティ、無ければ子の最初の 文字 (UI))。
int TextOf(const Scene& s, int button) {
    if (const game_production::SceneEntity* e = s.Find(button); e && e->FindComponent(reflect::TypeOf<game_ui::UiText>().name)) return button;
    for (const game_production::SceneEntity& e : s.Entities()) {
        if (e.data.parent == button && e.FindComponent(reflect::TypeOf<game_ui::UiText>().name)) return e.data.id;
    }
    return 0;
}

game_ui::UiService* UiOf(const ScriptWorld& w) {
    return w.services ? dynamic_cast<game_ui::UiService*>(w.services->Find(game_ui::kUiServiceName)) : nullptr;
}

// 今の言語と文字の表 (ゲーム UI のサービスが持つ。無い: 言語なし)。
struct Words {
    std::string lang;
    const game_ui::TextBook* book = nullptr;
};
Words WordsOf(ScriptWorld& w) {
    game_ui::UiService* ui = UiOf(w);
    if (!ui) return {};
    const game_ui::GameLanguage& l = ui->Language(&w);
    return {l.Current(), &l.Book()};
}

float Push(const game_production::PlayFrame& f, std::string_view name, const game_production::InputFrame& frame) {
    if (!f.actions || name.empty()) return 0;
    const game_production::InputAction* a = game_production::ActionOrStandard(*f.actions, name);
    return a ? std::max(0.f, game_production::EvaluateAction(*a, frame).axis) : 0.f;
}

}  // namespace

void DialogService::Warn(const std::string& text) const {
    if (host_.log) host_.log(1, std::format("会話「{}」: {}", name_, text));
}

bool DialogService::Start(ScriptWorld& world, const AssetRef& ref, int partner, int canvas, std::string* why) {
    auto fail = [&](std::string text) {
        if (why) *why = std::move(text);
        return false;
    };
    if (!world.scene) return fail("シーンがありません");
    Scene& s = *world.scene;
    const std::optional<std::string> bytes = ref.Empty() || !host_.asset ? std::nullopt : host_.asset(ref);
    if (!bytes) return fail("会話のファイルが見つかりません");
    std::string error;
    std::optional<Dialog> d = ReadDialog(*bytes, &error);
    if (!d) return fail(error);
    // 会話の窓: 名指したキャンバス、無ければシーンの最初の物。
    if (!Part<DialogBox>(s, canvas)) {
        canvas = 0;
        for (const game_production::SceneEntity& e : s.Entities()) {
            if (e.FindComponent(reflect::TypeOf<DialogBox>().name)) {
                canvas = e.data.id;
                break;
            }
        }
    }
    if (!canvas) return fail("シーンに「会話の窓 (UI)」がありません (追加 ▸ UI ▸ 会話の窓)");
    if (running_) Finish(world, false);
    dialog_ = std::move(*d);
    std::string fileName = host_.name ? host_.name(ref) : std::string();
    if (const size_t dot = fileName.rfind('.'); dot != std::string::npos && dot > 0) fileName.resize(dot);
    name_ = fileName.empty() ? ref.guid : fileName;
    partner_ = partner;
    canvas_ = canvas;
    running_ = true;
    startedNow_ = true;
    nextAsked_ = false;
    lastChoice_ = -1;
    log_.clear();
    SetActive(s, canvas_, true);
    if (host_.log) host_.log(0, std::format("会話「{}」を始めました ({} 行)", name_, dialog_.lines.size()));
    Advance(world, 0);
    return true;
}

void DialogService::Stop(ScriptWorld& world) {
    if (running_) Finish(world, true);
}

void DialogService::SceneSwitched(std::span<const int> kept) {
    // 窓が次のシーンへ移った (残す物) なら続ける。違う: 終える (エンティティは別物になった)。
    if (running_ && std::find(kept.begin(), kept.end(), canvas_) == kept.end()) running_ = false;
}

void DialogService::Advance(ScriptWorld& world, int from) {
    std::vector<int> events;
    std::vector<std::string> warnings;
    stop_ = RunDialog(dialog_, from, &world.globals, &events, &warnings);
    for (const std::string& w : warnings) Warn(w);
    for (const int i : events) {
        const DialogLine& l = dialog_.lines[static_cast<size_t>(i)];
        game_production::QueuedEvent e;
        e.name = l.event;
        e.number = l.amount;
        e.text = l.value;
        e.entity = partner_;
        e.scope = 0;  // 全部のエンティティに
        world.events.push_back(std::move(e));
    }
    switch (stop_.kind) {
        case DialogStopKind::Say: ShowSay(world); break;
        case DialogStopKind::Choice: ShowChoice(world); break;
        case DialogStopKind::End: Finish(world, true); break;
    }
}

void DialogService::ShowSay(ScriptWorld& world) {
    Scene& s = *world.scene;
    const DialogBox* box = Part<DialogBox>(s, canvas_);
    if (!box) return;
    const Words words = WordsOf(world);
    const DialogLine& line = dialog_.lines[static_cast<size_t>(stop_.line)];
    const DialogSpeaker* speaker = FindSpeaker(dialog_, line.speaker);
    const std::string name = speaker ? DialogText(speaker->name, words.lang, words.book, &world.globals) : std::string();
    full_ = DialogText(line.text, words.lang, words.book, &world.globals);
    total_ = CountChars(full_);
    shown_ = box->charsPerSecond > 0 ? 0.f : static_cast<float>(total_);
    skipTimer_ = 0;
    if (const int n = Id(box->nameText)) {
        SetText(s, n, name);
        SetActive(s, n, !name.empty());
    }
    const AssetRef& face = !line.face.Empty() ? line.face : speaker ? speaker->face : line.face;
    if (const int img = Id(box->faceImage)) {
        if (game_ui::UiImage* i = Part<game_ui::UiImage>(s, img)) i->image = face;
        SetActive(s, img, !face.Empty());
    }
    SetText(s, Id(box->bodyText), full_, static_cast<int>(shown_));
    SetActive(s, Id(box->bodyText), true);
    SetActive(s, Id(box->nextMark), false);
    for (const EntityRef& b : box->choices) SetActive(s, Id(b), false);
    buttonOption_.assign(box->choices.size(), -1);
    log_ += name.empty() ? full_ + "\n" : name + ": " + full_ + "\n";
    ++said_;
    saidName_ = name;
    saidSubtitle_ = box->subtitles;
    SetText(s, Id(box->logText), log_);
}

void DialogService::ShowChoice(ScriptWorld& world) {
    Scene& s = *world.scene;
    const DialogBox* box = Part<DialogBox>(s, canvas_);
    if (!box) return;
    const Words words = WordsOf(world);
    const DialogLine& line = dialog_.lines[static_cast<size_t>(stop_.line)];
    SetActive(s, Id(box->nextMark), false);
    // 選択肢の前の文はそのまま全部見せる (文字送りの途中で選択肢が来ない)。
    if (game_ui::UiText* t = Part<game_ui::UiText>(s, Id(box->bodyText))) t->visible = -1;
    buttonOption_.assign(box->choices.size(), -1);
    if (stop_.options.size() > box->choices.size()) {
        Warn(std::format("{} 行目: 選択肢が {} 個ありますが、会話の窓のボタンは {} 個です (多い分は出ません)", stop_.line + 1, stop_.options.size(),
                         box->choices.size()));
    }
    int first = 0;
    for (size_t k = 0; k < box->choices.size(); ++k) {
        const int button = Id(box->choices[k]);
        const bool used = k < stop_.options.size();
        SetActive(s, button, used);
        if (!used) continue;
        const int option = stop_.options[k];
        buttonOption_[k] = option;
        SetText(s, TextOf(s, button), DialogText(line.options[static_cast<size_t>(option)].text, words.lang, words.book, &world.globals));
        if (!first) first = button;
    }
    if (game_ui::UiService* ui = UiOf(world); ui && first) ui->Focus(first);  // キーとパッドで選べるように
}

void DialogService::Finish(ScriptWorld& world, bool tell) {
    running_ = false;
    if (world.scene) {
        Scene& s = *world.scene;
        if (const DialogBox* box = Part<DialogBox>(s, canvas_)) {
            for (const EntityRef& b : box->choices) SetActive(s, Id(b), false);
        }
        SetActive(s, canvas_, false);
    }
    if (tell) {
        game_production::QueuedEvent e;
        e.name = kDialogEndEvent;
        e.number = lastChoice_;
        e.text = name_;
        e.entity = partner_;
        world.events.push_back(std::move(e));
    }
}

bool DialogService::Choose(ScriptWorld& world, int option) {
    if (!running_ || stop_.kind != DialogStopKind::Choice || !world.scene) return false;
    if (std::find(stop_.options.begin(), stop_.options.end(), option) == stop_.options.end()) return false;
    lastChoice_ = option;
    const DialogLine& line = dialog_.lines[static_cast<size_t>(stop_.line)];
    const Words words = WordsOf(world);
    log_ += "→ " + DialogText(line.options[static_cast<size_t>(option)].text, words.lang, words.book, &world.globals) + "\n";
    if (const DialogBox* box = Part<DialogBox>(*world.scene, canvas_)) SetText(*world.scene, Id(box->logText), log_);
    std::vector<std::string> warnings;
    const int next = AfterChoice(dialog_, stop_.line, option, &warnings);
    for (const std::string& w : warnings) Warn(w);
    Advance(world, next);
    return true;
}

void DialogService::SetVisible(Scene& s) {
    const DialogBox* box = Part<DialogBox>(s, canvas_);
    if (!box) return;
    const bool done = shown_ >= static_cast<float>(total_);
    if (game_ui::UiText* t = Part<game_ui::UiText>(s, Id(box->bodyText))) t->visible = done ? -1 : static_cast<int>(shown_);
    SetActive(s, Id(box->nextMark), done);
}

void DialogService::Frame(const game_production::PlayFrame& f) {
    const bool asked = nextAsked_;
    nextAsked_ = false;
    const bool fresh = startedNow_;
    startedNow_ = false;
    if (!running_ || !f.world || !f.world->scene) return;
    ScriptWorld& world = *f.world;
    Scene& s = *world.scene;
    const DialogBox* box = Part<DialogBox>(s, canvas_);
    if (!box) {  // 窓が消された
        Finish(world, true);
        return;
    }
    bool submit = asked, skip = false;
    if (f.actions && f.input && f.inputBefore && !fresh) {
        submit = submit || game_ui::ReadUiKeys(*f.actions, *f.input, *f.inputBefore).submit;
        skip = Push(f, box->skipAction, *f.input) >= 0.5f;
    }
    if (f.pointerWentUp && !fresh) submit = true;

    if (stop_.kind == DialogStopKind::Choice) {
        // 選択肢のボタン: ゲーム UI のサービスがこのフレームに押された物を知っている (このサービスの前に動く)。
        game_ui::UiService* ui = UiOf(world);
        if (!ui) return;
        for (const int clicked : ui->Clicked()) {
            for (size_t k = 0; k < box->choices.size() && k < buttonOption_.size(); ++k) {
                if (Id(box->choices[k]) == clicked && buttonOption_[k] >= 0) {
                    Choose(world, buttonOption_[k]);
                    return;
                }
            }
        }
        return;
    }
    // 話す: 文字送り → 出し終えたら決定で次へ。
    if (shown_ < static_cast<float>(total_)) {
        if (submit || skip) {
            shown_ = static_cast<float>(total_);
        } else {
            shown_ = std::min(static_cast<float>(total_), shown_ + box->charsPerSecond * std::max(f.dt, 0.f));
        }
        SetVisible(s);
        return;
    }
    SetVisible(s);
    if (skip) {
        skipTimer_ += std::max(f.dt, 0.f);
        if (skipTimer_ < kSkipStep) return;
        submit = true;
    }
    if (submit) Advance(world, stop_.line + 1);
}

std::unique_ptr<game_production::PlayService> CreateDialogService(const game_production::PlayHost& host) {
    return std::make_unique<DialogService>(host);
}

}  // namespace rm::game_dialog
