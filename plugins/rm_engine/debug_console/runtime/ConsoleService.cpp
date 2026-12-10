#include "rm_engine/debug_console/runtime/ConsoleService.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "rm_engine/debug_console/runtime/ConsoleLayout.h"
#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <utility>

namespace rm::debug_console {

namespace {

using game_production::ScriptWorld;

constexpr size_t kMaxPending = 2000;  // フレームの間に溜めるログ (多すぎる分は古いものから捨てる)
constexpr int kMaxRunDepth = 8;
// 持ち主の分からないスクリプトのコマンド (フックの外で足した): ゲームの終わりまで残る
constexpr char kNoOwner = 0;

LineKind KindOf(int level) { return level >= 2 ? LineKind::Error : level == 1 ? LineKind::Warn : LineKind::Info; }

// スクリプトがくれた中身 (DLL の関数とデータ)。コマンドが消えると (最後の写しが消えると) DLL の関数で片付ける。
struct ScriptCommand {
    ConsoleService::RunFn run = nullptr;
    void* user = nullptr;
    ConsoleService::ReleaseFn release = nullptr;
    ScriptCommand() = default;
    ScriptCommand(const ScriptCommand&) = delete;
    ScriptCommand& operator=(const ScriptCommand&) = delete;
    ~ScriptCommand() {
        if (release) game_production::CallScriptRelease(release, user);
    }
};

}  // namespace

ConsoleService::ConsoleService(const game_production::PlayHost& host) : host_(host) {
    if (host_.registry) {
        for (const auto& c : host_.registry->Contributions<game_production::PlayLinesInfo>(game_production::kPlayLinesPoint)) {
            if (c.item->name && c.item->lines) state_.lines.push_back({c.item->name, c.item->label ? c.item->label : c.item->name, c.item->lines});
        }
    }
    AddBuiltins(console_, state_);
    sink_ = log::AddSink([this](const log::Entry& e) {
        std::lock_guard lock(logLock_);
        pending_.emplace_back(static_cast<int>(e.level), e.text);
        if (pending_.size() > kMaxPending) pending_.erase(pending_.begin(), pending_.begin() + static_cast<ptrdiff_t>(pending_.size() - kMaxPending));
    });
}

ConsoleService::~ConsoleService() {
    log::RemoveSink(sink_);
    if (ScriptWorld* w = state_.world) {
        w->UnwatchScriptEnd(this);
        w->keyboardTaken = false;
        if (state_.scriptLines) w->debug = nullptr;
    }
    console_.RemoveOwnedBy(nullptr);  // (スクリプトのコマンドを、DLL があるうちに片付ける: ホストはスクリプトより先にサービスを消す)
}

void ConsoleService::Attach(ScriptWorld& world) {
    if (state_.world == &world) return;
    if (state_.world) state_.world->UnwatchScriptEnd(this);
    state_.world = &world;
    world.WatchScriptEnd(this, &ConsoleService::ScriptEnded);
}

void ConsoleService::ScriptEnded(void* who, const void* script) {
    // (script が null: 全部のスクリプトが終わる - スクリプトが足したもの全部)
    static_cast<ConsoleService*>(who)->console_.RemoveOwnedBy(script);
}

void ConsoleService::DrainLog() {
    std::vector<std::pair<int, std::string>> got;
    {
        std::lock_guard lock(logLock_);
        got.swap(pending_);
    }
    for (const auto& [level, text] : got) console_.Print(KindOf(level), text);
    if (!got.empty() && scroll_ > 0) scroll_ += got.size();  // (前の行を見ている間は、見ている所を動かさない)
}

void ConsoleService::Frame(const game_production::PlayFrame& f) {
    if (f.world) Attach(*f.world);
    ScriptWorld* w = state_.world;
    const double dt = w ? w->unscaledDt : f.dt;
    clock_ += std::max(dt, 0.0);
    console_.SetClock(clock_);
    DrainLog();
    ++fpsFrames_;
    fpsTime_ += std::max(dt, 0.0);
    if (fpsTime_ >= 0.5) {
        fps_ = static_cast<float>(fpsFrames_ / fpsTime_);
        fpsFrames_ = 0;
        fpsTime_ = 0;
    }
    if (!w) return;
    const ConsoleLayout layout = LayoutFor(f.screen);
    pageRows_ = std::max<size_t>(1, layout.rows - 1);
    // 開くキー (ゲームの設定。Play 中に変えてもよい)。キーボードを取っている間も rawNow はそのまま読める。
    const game_production::InputControl key =
        host_.settings ? host_.settings->debugConsole.key : game_production::InputControl::Backquote;
    const bool keyDown = game_production::ControlValue(w->rawNow, key) >= 0.5f;
    const bool keyWas = game_production::ControlValue(w->rawBefore, key) >= 0.5f;
    if (keyDown && !keyWas) SetOpen(!open_);
    if (open_) {
        // (開くキーを押している間に来た文字は捨てる: ` や @ が入力の行に入らない)
        if (f.typed) Type(*f.typed, keyDown);
        if (open_ && w->rawNow.wheel != 0) {
            const float lines = w->rawNow.wheel * 3;
            if (lines > 0) {
                scroll_ += static_cast<size_t>(lines);
            } else {
                scroll_ -= std::min(scroll_, static_cast<size_t>(-lines));
            }
        }
    }
    if (open_) {
        w->keyboardTaken = true;
        if (f.textInput) {
            f.textInput->want = true;
            f.textInput->x = layout.input.x, f.textInput->y = layout.input.y;
            f.textInput->w = layout.input.w, f.textInput->h = layout.input.h;
        }
    } else if (w->keyboardTaken && !game_production::AnyKeyboardKeyDown(w->rawNow)) {
        w->keyboardTaken = false;  // (閉じたキー・Enter を離すまではゲームに渡さない)
    }
    // 見ている所が行の数を越えない
    size_t shown = 0;
    for (const ConsoleLine& l : console_.Lines()) shown += console_.Shown(l) ? 1 : 0;
    scroll_ = std::min(scroll_, shown > layout.rows ? shown - layout.rows : 0);
    DrawSwitchedLines(state_, f.scene);
}

void ConsoleService::SetOpen(bool open) {
    if (open_ == open) return;
    open_ = open;
    composition_.clear();
    if (open_ && !hinted_) {
        hinted_ = true;
        console_.Reply("デバッグコンソール: help でコマンドの一覧。閉じる: 開いたキーか Esc");
    }
}

void ConsoleService::Type(const ui::TypedText& typed, bool dropChars) {
    if (!dropChars) {
        std::wstring chars;
        for (wchar_t c : typed.chars + typed.imeResult) {
            if (c >= 0x20 && c != 0x7F) chars += c;  // (Enter・Tab・Esc・Ctrl+ の文字は、キーとして下で扱う)
        }
        if (!chars.empty()) edit_.Insert(chars);
    }
    composition_ = typed.imeComposition;
    for (const ui::KeyEvent& k : typed.keys) {
        PressKey(k);
        if (!open_) break;  // (Esc で閉じた)
    }
}

void ConsoleService::PressKey(const ui::KeyEvent& k) {
    using ui::Key;
    switch (k.key) {
    case Key::Enter: {
        const std::string line = WideToUtf8(edit_.Text());
        edit_.SetText(L"");
        scroll_ = 0;
        ++runDepth_;
        console_.Submit(line);
        --runDepth_;
        break;
    }
    case Key::Escape:
        if (!edit_.Text().empty()) {
            edit_.SetText(L"");
        } else {
            SetOpen(false);
        }
        break;
    case Key::Left: edit_.MoveLeft(k.shift, k.ctrl); break;
    case Key::Right: edit_.MoveRight(k.shift, k.ctrl); break;
    case Key::Home: edit_.Home(k.shift); break;
    case Key::End: edit_.End(k.shift); break;
    case Key::Backspace: edit_.Backspace(k.ctrl); break;
    case Key::Delete: edit_.Delete(k.ctrl); break;
    case Key::Up:
        if (const auto line = console_.HistoryBack(WideToUtf8(edit_.Text()))) {
            edit_.SetText(Utf8ToWide(*line));
            edit_.End(false);
        }
        break;
    case Key::Down:
        if (const auto line = console_.HistoryForward()) {
            edit_.SetText(Utf8ToWide(*line));
            edit_.End(false);
        }
        break;
    case Key::Tab: {
        const std::string now = WideToUtf8(edit_.Text());
        const std::string done = console_.Complete(now);
        if (done != now) {
            edit_.SetText(Utf8ToWide(done));
            edit_.End(false);
        }
        break;
    }
    case Key::PageUp: scroll_ += pageRows_; break;
    case Key::PageDown: scroll_ -= std::min(scroll_, pageRows_); break;
    case Key::A:
        if (k.ctrl) edit_.SelectAll();
        break;
    case Key::Z:
        if (k.ctrl) edit_.Undo();
        break;
    case Key::Y:
        if (k.ctrl) edit_.Redo();
        break;
    default: break;
    }
}

bool ConsoleService::AddScriptCommand(ScriptWorld& world, std::string_view name, std::string_view alias, std::string_view help, RunFn run,
                                      void* user, ReleaseFn release, std::string* why) {
    Attach(world);
    auto holder = std::make_shared<ScriptCommand>();
    holder->run = run;
    holder->user = user;
    holder->release = release;
    const void* owner = world.currentScript ? world.currentScript : &kNoOwner;
    const int ownerEntity = world.currentEntity;
    ScriptWorld* w = &world;
    Command c;
    c.name = std::string(name);
    c.alias = std::string(alias);
    c.help = help.empty() ? std::string("(スクリプトのコマンド)") : std::string(help);
    c.owner = owner;
    const std::string commandName = c.name;
    c.run = [this, holder, owner, ownerEntity, w, commandName](Console& console, std::span<const std::string> args) {
        std::vector<const char*> argv;
        argv.reserve(args.size());
        for (const std::string& a : args) argv.push_back(a.c_str());
        // (スクリプトの中から API を呼ぶとき、そのスクリプトが呼んだことにする: コルーチンの持ち主・イベントの送り主)
        const void* scriptBefore = w->currentScript;
        const int entityBefore = w->currentEntity;
        if (owner != &kNoOwner) {
            w->currentScript = owner;
            w->currentEntity = ownerEntity;
        }
        const unsigned long code = game_production::CallScriptCommand(holder->run, holder->user, static_cast<uint32_t>(argv.size()),
                                                                      argv.empty() ? nullptr : argv.data());
        w->currentScript = scriptBefore;
        w->currentEntity = entityBefore;
        if (code != 0) {
            const std::string text = std::format("コマンド {} の中で止まりました: {}", commandName, game_production::ScriptFaultText(code));
            console.Fail(text);
            if (w->log) w->log(2, std::format("デバッグコンソール: {} (このコマンドは外しました)", text));
            holder->release = nullptr;  // (壊れたかもしれない DLL のデータは放さない)
            RemoveScriptCommand(commandName);
        }
    };
    return console_.Add(std::move(c), why);
}

bool ConsoleService::RemoveScriptCommand(std::string_view name) {
    const Command* c = console_.Find(name);
    if (!c || !c->owner) return false;
    return console_.Remove(name);
}

void ConsoleService::Print(int level, std::string_view text) {
    console_.Print(level >= 2 ? LineKind::Fail : level == 1 ? LineKind::Warn : LineKind::Reply, text);
}

bool ConsoleService::RunLine(ScriptWorld& world, std::string_view line) {
    Attach(world);
    if (runDepth_ >= kMaxRunDepth) {
        console_.Fail("コマンドの中からコマンドを呼ぶのが深すぎます (止めました)");
        return false;
    }
    ++runDepth_;
    const bool ok = console_.Run(line, true);  // (スクリプトが動かした行は、打った行の履歴には入れない)
    --runDepth_;
    return ok;
}

}  // namespace rm::debug_console
