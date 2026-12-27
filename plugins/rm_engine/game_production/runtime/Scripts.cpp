#include "rm_engine/game_production/runtime/Scripts.h"

#include "rm_engine/game_production/runtime/Systems.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "base/Utf.h"
#include "platform/Shell.h"
#include "platform/Win.h"
#include "rm_engine/game_production/runtime/Ghost.h"
#include "rm_engine/game_production/runtime/KeyConfig.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_production/runtime/PlayerComfort.h"
#include "rm_engine/game_production/runtime/Replay.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "rm_engine/game_production/runtime/ScriptLook.h"
#include "rm_engine/game_production/runtime/WorldSave.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <system_error>
#include <array>
#include <atomic>
#include <mutex>
#include <optional>
#include <utility>

namespace rm::game_production {

namespace {

ScriptWorld& W(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

SceneEntity* EntityOf(void* ctx, RmEntityId id) {
    ScriptWorld& w = W(ctx);
    if (!w.scene || id == 0 || id > static_cast<RmEntityId>(std::numeric_limits<int>::max())) return nullptr;
    return w.scene->Find(static_cast<int>(id));
}

// --- 核の表 (RmCoreApi): どのエンジンも渡す ----------------------------------------------------
void ApiLog(void* ctx, int level, const char* text) {
    if (W(ctx).log) W(ctx).log(level, text ? text : "");
}
float ApiDeltaTime(void* ctx) { return W(ctx).dt; }
double ApiTime(void* ctx) { return W(ctx).time; }
RmEntityId ApiFindByName(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    if (!w.scene || !name) return 0;
    for (const TreeEntry& t : w.scene->TreeOrder()) {
        if (t.entity->data.name == name) return static_cast<RmEntityId>(t.entity->data.id);
    }
    return 0;
}
int ApiExists(void* ctx, RmEntityId e) { return EntityOf(ctx, e) ? 1 : 0; }
int ApiIsActive(void* ctx, RmEntityId e) {
    ScriptWorld& w = W(ctx);
    size_t steps = 0;
    for (const SceneEntity* x = EntityOf(ctx, e); x && steps++ <= w.scene->Entities().size(); x = w.scene->Find(x->data.parent)) {
        if (!x->data.active) return 0;
        if (x->data.parent == 0) return 1;
    }
    return 0;
}
void ApiSetActive(void* ctx, RmEntityId e, int active) {
    if (SceneEntity* x = EntityOf(ctx, e)) x->data.active = active != 0;
}
uint32_t ApiGetName(void* ctx, RmEntityId e, char* buf, uint32_t cap) {
    const SceneEntity* x = EntityOf(ctx, e);
    const std::string& name = x ? x->data.name : std::string();
    if (buf && cap > 0) {
        const size_t n = std::min<size_t>(name.size(), cap - 1);
        std::memcpy(buf, name.data(), n);
        buf[n] = '\0';
    }
    return static_cast<uint32_t>(name.size());
}
RmEntityId ApiParent(void* ctx, RmEntityId e) {
    const SceneEntity* x = EntityOf(ctx, e);
    return x ? static_cast<RmEntityId>(x->data.parent) : 0;
}
bool KeyIn(const InputFrame& f, int vk) { return vk > 0 && vk < 256 && f.keys[static_cast<size_t>(vk)] != 0; }
int ApiKeyDown(void* ctx, int vk) { return KeyIn(W(ctx).inputNow, vk) ? 1 : 0; }
int ApiKeyPressed(void* ctx, int vk) { return KeyIn(W(ctx).inputNow, vk) && !KeyIn(W(ctx).inputBefore, vk) ? 1 : 0; }
int ApiKeyReleased(void* ctx, int vk) { return !KeyIn(W(ctx).inputNow, vk) && KeyIn(W(ctx).inputBefore, vk) ? 1 : 0; }
RmEntityId ApiCamera(void* ctx) { return W(ctx).camera; }
void ApiSetCamera(void* ctx, RmEntityId e) { W(ctx).camera = e; }
void* ApiGetScript(void* ctx, RmEntityId e, const char* typeName, uint32_t nth) {
    SceneEntity* x = EntityOf(ctx, e);
    Component* c = x && typeName ? x->FindComponent(typeName, nth) : nullptr;
    return c && c->Known() ? c->value.Get() : nullptr;
}
// how: null = ゲームの既定の演出。
int LoadSceneAt(void* ctx, int32_t index, const SceneTransition* how) {
    ScriptWorld& w = W(ctx);
    if (index < 0 || static_cast<size_t>(index) >= w.sceneNames.size()) {
        if (w.log) w.log(1, std::format("Game::LoadScene({}): その番号のシーンはありません (ゲームのシーンは {} 個)", index, w.sceneNames.size()));
        return 0;
    }
    return AskScene(w, index, how) ? 1 : 0;
}
int LoadSceneNamed(void* ctx, const char* name, const SceneTransition* how) {
    ScriptWorld& w = W(ctx);
    const std::string_view n = name ? name : "";
    if (const auto at = FindSceneByName(w.sceneNames, n)) return AskScene(w, static_cast<int>(*at), how) ? 1 : 0;
    if (w.log) w.log(1, std::format("Game::LoadScene(\"{}\"): そのシーンはゲームのシーンの一覧にありません (シーン パネルで足します)", n));
    return 0;
}
int ApiLoadSceneAt(void* ctx, int32_t index) { return LoadSceneAt(ctx, index, nullptr); }
int ApiLoadScene(void* ctx, const char* name) { return LoadSceneNamed(ctx, name, nullptr); }
uint32_t ApiSceneName(void* ctx, char* buf, uint32_t cap) {
    const ScriptWorld& w = W(ctx);
    static const std::string kNone;
    const std::string& name = w.sceneIndex >= 0 && static_cast<size_t>(w.sceneIndex) < w.sceneNames.size() ? w.sceneNames[static_cast<size_t>(w.sceneIndex)] : kNone;
    if (buf && cap > 0) {
        const size_t n = std::min<size_t>(name.size(), cap - 1);
        std::memcpy(buf, name.data(), n);
        buf[n] = '\0';
    }
    return static_cast<uint32_t>(name.size());
}
int32_t ApiSceneIndex(void* ctx) { return W(ctx).sceneIndex; }
int32_t ApiSceneCount(void* ctx) { return static_cast<int32_t>(W(ctx).sceneNames.size()); }

// --- ゲーム制作の持つ部品 (RmApi::part に名前で渡す。プラグインの部品と同じ) ----------------------
// アクション名での入力: 今のフレームと前のフレーム。ゲーム設定の 入力 で調べる。
// 切り替えにしたアクション (ScriptWorld::Toggle) は、押すたびに変わるオン / オフを押している扱いに。
int ApiInputDown(void* ctx, const char* name) {
    const InputAction* a = W(ctx).Action(name);
    if (const ToggleLatch* t = a ? W(ctx).Toggle(*a, -1) : nullptr) return t->on ? 1 : 0;
    return a && EvaluateAction(*a, W(ctx).inputNow).down ? 1 : 0;
}
int ApiInputPressed(void* ctx, const char* name) {
    const InputAction* a = W(ctx).Action(name);
    if (const ToggleLatch* t = a ? W(ctx).Toggle(*a, -1) : nullptr) return t->on && !t->before ? 1 : 0;
    return a && EvaluateAction(*a, W(ctx).inputNow).down && !EvaluateAction(*a, W(ctx).inputBefore).down ? 1 : 0;
}
int ApiInputReleased(void* ctx, const char* name) {
    const InputAction* a = W(ctx).Action(name);
    if (const ToggleLatch* t = a ? W(ctx).Toggle(*a, -1) : nullptr) return !t->on && t->before ? 1 : 0;
    return a && !EvaluateAction(*a, W(ctx).inputNow).down && EvaluateAction(*a, W(ctx).inputBefore).down ? 1 : 0;
}
float ApiInputAxis(void* ctx, const char* name) {
    const InputAction* a = W(ctx).Action(name);
    if (const ToggleLatch* t = a ? W(ctx).Toggle(*a, -1) : nullptr) return t->on ? 1.0f : 0.0f;
    return a ? EvaluateAction(*a, W(ctx).inputNow).axis : 0.0f;
}
constexpr RmInputApi kInput{&ApiInputDown, &ApiInputPressed, &ApiInputReleased, &ApiInputAxis};

// グローバル変数を名前で: 数値はスクリプトの型と変数の型の間で変換する。文字の変数は文字としてだけ
// 読み書きする。
int Components(uint32_t type) { return type == RmField_Vec3 ? 3 : type == RmField_Vec2 ? 2 : 1; }
bool NumberKind(uint32_t type) {
    return type == RmField_Bool || type == RmField_Int || type == RmField_Float || type == RmField_Vec2 || type == RmField_Vec3;
}
int ApiGlobalGet(void* ctx, const char* name, uint32_t type, void* out) {
    ScriptWorld& w = W(ctx);
    const GlobalValue* g = w.Global(name);
    if (!g || !out || !NumberKind(type)) return 0;
    if (g->type == GlobalType::String) {
        w.TellOnce(std::string("global-text:") + name, std::format("グローバル変数「{}」は文字です。GlobalVar<std::string> で読みます", name));
        return 0;
    }
    if (type == RmField_Bool) {
        *static_cast<int32_t*>(out) = g->v[0] != 0 ? 1 : 0;
    } else if (type == RmField_Int) {
        *static_cast<int32_t*>(out) = static_cast<int32_t>(g->v[0]);
    } else {
        for (int i = 0; i < Components(type); ++i) static_cast<float*>(out)[i] = static_cast<float>(g->v[i]);
    }
    return 1;
}
int ApiGlobalSet(void* ctx, const char* name, uint32_t type, const void* value) {
    ScriptWorld& w = W(ctx);
    GlobalValue* g = w.Global(name);
    if (!g || !value || !NumberKind(type)) return 0;
    if (g->type == GlobalType::String) {
        w.TellOnce(std::string("global-text:") + name, std::format("グローバル変数「{}」は文字です。GlobalVar<std::string> で書きます", name));
        return 0;
    }
    double in[3]{};
    const int n = Components(type);
    if (type == RmField_Bool || type == RmField_Int) {
        in[0] = static_cast<double>(*static_cast<const int32_t*>(value));
    } else {
        for (int i = 0; i < n; ++i) in[i] = static_cast<double>(static_cast<const float*>(value)[i]);
    }
    // 変数の型に合わせる: ふつうの数値は x を取る。ベクトルはスクリプトが渡したものを取る (残りはそのまま)。
    GlobalValue next = *g;
    if (g->type == GlobalType::Vec2 || g->type == GlobalType::Vec3) {
        for (int i = 0; i < n && i < (g->type == GlobalType::Vec3 ? 3 : 2); ++i) next.v[i] = in[i];
    } else if (auto fitted = GlobalFromJson(g->type, json::Value(in[0]))) {
        next = std::move(*fitted);
    }
    *g = next;
    return 1;
}
uint64_t ApiGlobalGetString(void* ctx, const char* name, char* buf, uint64_t cap) {
    const GlobalValue* g = W(ctx).Global(name);
    const std::string text = g ? FormatGlobalValue(*g) : std::string();
    if (buf && cap > 0) {
        const size_t n = std::min<size_t>(text.size(), static_cast<size_t>(cap - 1));
        std::memcpy(buf, text.data(), n);
        buf[n] = '\0';
    }
    return text.size();
}
int ApiGlobalSetString(void* ctx, const char* name, const char* utf8, uint64_t len) {
    ScriptWorld& w = W(ctx);
    GlobalValue* g = w.Global(name);
    if (!g) return 0;
    const std::string_view text = utf8 ? std::string_view(utf8, static_cast<size_t>(len)) : std::string_view();
    auto v = ParseGlobalValue(g->type, text);
    if (!v) {
        w.TellOnce(std::string("global-parse:") + name, std::format("グローバル変数「{}」に「{}」は入りません (型が違います)", name, text));
        return 0;
    }
    *g = std::move(*v);
    return 1;
}
constexpr RmGlobalsApi kGlobals{&ApiGlobalGet, &ApiGlobalSet, &ApiGlobalGetString, &ApiGlobalSetString};

// 保存: すべてのグローバル変数を <saveFolder>/save_<slot>.json に書く。
int ApiSaveWrite(void* ctx, const char* slot) {
    ScriptWorld& w = W(ctx);
    std::string why;
    const std::string s = slot ? slot : "";
    if (WriteSave(w.globals, w.saveFolder, s, &why)) return 1;
    if (w.log) w.log(1, std::format("Save::Write(\"{}\"): 書けませんでした: {}", s, why));
    return 0;
}
int ApiSaveRead(void* ctx, const char* slot) {
    ScriptWorld& w = W(ctx);
    std::string why;
    std::vector<std::string> warnings;
    const std::string s = slot ? slot : "";
    const bool ok = ReadSave(w.globals, w.saveFolder, s, &warnings, &why);
    if (w.log) {
        for (const std::string& m : warnings) w.log(1, m);
        // (ゲームの初回起動では「まだ保存がない」のがふつう。スクリプトの false がそれを伝える。
        // 読めない保存がある場合だけ知らせる)
        if (!ok && SaveExists(w.saveFolder, s)) w.log(1, std::format("Save::Read(\"{}\"): 読めませんでした: {}", s, why));
    }
    return ok ? 1 : 0;
}
int ApiSaveExists(void* ctx, const char* slot) { return SaveExists(W(ctx).saveFolder, slot ? slot : "") ? 1 : 0; }
int ApiSaveRemove(void* ctx, const char* slot) {
    ScriptWorld& w = W(ctx);
    std::string why;
    const std::string s = slot ? slot : "";
    if (DeleteSave(w.saveFolder, s, &why)) return 1;
    if (w.log) w.log(1, std::format("Save::Delete(\"{}\"): 消せませんでした: {}", s, why));
    return 0;
}
constexpr RmSaveApi kSave{&ApiSaveWrite, &ApiSaveRead, &ApiSaveExists, &ApiSaveRemove};

}  // namespace

// 世界のセーブ (版 2。WorldSave.h・docs/SAVE.md): グローバル変数と、「セーブする」を付けた物の状態を
// 同じスロットに書く。読むときはグローバル変数をすぐ、世界はフレームの後で (SwitchAskedScene)。
std::optional<json::Value> CaptureScriptWorld(const ScriptWorld& w) {
    if (!w.scene) return std::nullopt;
    WorldScene name;
    if (w.sceneIndex >= 0 && static_cast<size_t>(w.sceneIndex) < w.sceneNames.size()) name.name = w.sceneNames[static_cast<size_t>(w.sceneIndex)];
    if (w.sceneIndex >= 0 && static_cast<size_t>(w.sceneIndex) < w.sceneIds.size()) name.id = w.sceneIds[static_cast<size_t>(w.sceneIndex)];
    const std::vector<std::string> placement = w.registry ? PlacementTypes(*w.registry) : std::vector<std::string>{};
    // (このフレームの終わりに消える物は入れない: Destroy した物はもう無い物)
    const std::vector<const WorldSavePartInfo*> parts = w.registry ? WorldSaveParts(*w.registry) : std::vector<const WorldSavePartInfo*>{};
    // (シーンを切り替えても残す物と、重ねて読んだシーンの物も入れない: このシーンに属さない。docs/SCENE_LOADING.md 4 章)
    const std::vector<int> leaving = NotOfScene(*w.scene, w);
    return CaptureWorld(*w.scene, w.sceneBase, placement, name, leaving, parts, &w.sceneBaselines);
}

bool AskSavedWorld(ScriptWorld& w, const json::Value& doc, std::string_view who) {
    const json::Value* world = doc.Find(kWorldSaveKey);
    if (!world || !world->IsObject()) {
        if (w.log) w.log(1, std::format("{}: このセーブには世界がありません (Save::WriteWorld で書きます)", who));
        return false;
    }
    const auto at = FindSavedScene(*world, w.sceneNames, w.sceneIds);
    if (!at) {
        if (w.log) w.log(1, std::format("{}: セーブしたシーン「{}」がゲームのシーンの一覧にありません", who, SavedScene(*world).name));
        return false;
    }
    // 切り替えの途中なら捨てる (変数も戻さない)。
    if (!AskScene(w, static_cast<int>(*at), nullptr)) return false;
    std::vector<std::string> warnings;
    w.globals.FromSave(doc, &warnings);
    if (w.log) {
        for (const std::string& m : warnings) w.log(1, m);
    }
    w.worldAsked = *world;
    w.worldAskedScene = static_cast<int>(*at);
    return true;
}

namespace {

int ApiSaveWriteWorld(void* ctx, const char* slot) {
    ScriptWorld& w = W(ctx);
    const std::string s = slot ? slot : "";
    std::string why = "Play しているシーンがありません";
    if (const auto world = CaptureScriptWorld(w)) {
        if (WriteSave(w.globals, w.saveFolder, s, &why, &*world)) return 1;
    }
    if (w.log) w.log(1, std::format("Save::WriteWorld(\"{}\"): 書けませんでした: {}", s, why));
    return 0;
}
int ApiSaveReadWorld(void* ctx, const char* slot) {
    ScriptWorld& w = W(ctx);
    const std::string s = slot ? slot : "";
    std::string why;
    const auto doc = ReadSaveDoc(w.saveFolder, s, &why);
    if (!doc) {
        // (まだセーブが無いのはふつう: false で伝える。読めないセーブがあるときだけ知らせる)
        if (w.log && SaveExists(w.saveFolder, s)) w.log(1, std::format("Save::ReadWorld(\"{}\"): 読めませんでした: {}", s, why));
        return 0;
    }
    return AskSavedWorld(w, *doc, std::format("Save::ReadWorld(\"{}\")", s)) ? 1 : 0;
}
int ApiSaveHasWorld(void* ctx, const char* slot) {
    std::string why;
    const auto doc = ReadSaveDoc(W(ctx).saveFolder, slot ? slot : "", &why);
    return doc && doc->Get(kWorldSaveKey).IsObject() ? 1 : 0;
}
constexpr RmSaveApi2 kSave2{&ApiSaveWrite,      &ApiSaveRead,      &ApiSaveExists,  &ApiSaveRemove,
                            &ApiSaveWriteWorld, &ApiSaveReadWorld, &ApiSaveHasWorld};

// 入力 バージョン 2: プレイヤーごと、とプレイヤーの割り当て。
int ApiInput2Down(void* ctx, const char* name, int32_t player) {
    ScriptWorld& w = W(ctx);
    const InputAction* a = w.Action(name);
    if (const ToggleLatch* t = a ? w.Toggle(*a, player) : nullptr) return t->on ? 1 : 0;
    return a && EvaluateAction(*a, w.inputNow, player, w.keyboardPlayer).down ? 1 : 0;
}
int ApiInput2Pressed(void* ctx, const char* name, int32_t player) {
    ScriptWorld& w = W(ctx);
    const InputAction* a = w.Action(name);
    if (const ToggleLatch* t = a ? w.Toggle(*a, player) : nullptr) return t->on && !t->before ? 1 : 0;
    return a && EvaluateAction(*a, w.inputNow, player, w.keyboardPlayer).down && !EvaluateAction(*a, w.inputBefore, player, w.keyboardPlayer).down ? 1 : 0;
}
int ApiInput2Released(void* ctx, const char* name, int32_t player) {
    ScriptWorld& w = W(ctx);
    const InputAction* a = w.Action(name);
    if (const ToggleLatch* t = a ? w.Toggle(*a, player) : nullptr) return !t->on && t->before ? 1 : 0;
    return a && !EvaluateAction(*a, w.inputNow, player, w.keyboardPlayer).down && EvaluateAction(*a, w.inputBefore, player, w.keyboardPlayer).down ? 1 : 0;
}
float ApiInput2Axis(void* ctx, const char* name, int32_t player) {
    ScriptWorld& w = W(ctx);
    const InputAction* a = w.Action(name);
    if (const ToggleLatch* t = a ? w.Toggle(*a, player) : nullptr) return t->on ? 1.0f : 0.0f;
    return a ? EvaluateAction(*a, w.inputNow, player, w.keyboardPlayer).axis : 0.0f;
}
int ApiPadConnected(void* ctx, int32_t player) {
    const ScriptWorld& w = W(ctx);
    return player >= 0 && player < kPlayers && w.inputNow.padConnected[static_cast<size_t>(player)] ? 1 : 0;
}
void ApiVibrate(void* ctx, int32_t player, float low, float high, float seconds) {
    ScriptWorld& w = W(ctx);
    if (w.vibrate && player >= 0 && player < kPlayers) w.vibrate(w.playerPad[static_cast<size_t>(player)], low, high, seconds);
}
// プレイヤー自身の一覧 (スクリプトが初めて変えたときに、設定のものから作る)。
std::vector<InputAction>& PlayerActions(ScriptWorld& w) {
    if (!w.playerActions) w.playerActions = w.Actions();
    return *w.playerActions;
}
InputAction* PlayerAction(ScriptWorld& w, const char* name) {
    if (!name || !w.Action(name)) return nullptr;  // (無いときは 1 回だけ知らせる)
    for (InputAction& a : PlayerActions(w)) {
        if (a.name == name) return &a;
    }
    return nullptr;
}
uint32_t ApiBindingCount(void* ctx, const char* name) {
    const InputAction* a = W(ctx).Action(name);
    return a ? static_cast<uint32_t>(a->bindings.size()) : 0;
}
int ApiBinding(void* ctx, const char* name, uint32_t index, int32_t* control, float* scale) {
    const InputAction* a = W(ctx).Action(name);
    if (!a || index >= a->bindings.size()) return 0;
    if (control) *control = static_cast<int32_t>(a->bindings[index].control);
    if (scale) *scale = a->bindings[index].scale;
    return 1;
}
int ApiSetBinding(void* ctx, const char* name, uint32_t index, int32_t control, float scale) {
    InputAction* a = PlayerAction(W(ctx), name);
    if (!a || index > a->bindings.size() || !std::isfinite(scale)) return 0;  // (NaN がアクションと input.json に残ってしまう)
    const InputBinding b{static_cast<InputControl>(control), std::clamp(scale, -1.0f, 1.0f)};
    if (index == a->bindings.size()) {
        a->bindings.push_back(b);
    } else {
        a->bindings[index] = b;
    }
    return 1;
}
int ApiRemoveBinding(void* ctx, const char* name, uint32_t index) {
    InputAction* a = PlayerAction(W(ctx), name);
    if (!a || index >= a->bindings.size()) return 0;
    a->bindings.erase(a->bindings.begin() + index);
    return 1;
}
void ApiResetBindings(void* ctx) { W(ctx).playerActions.reset(); }
int ApiSaveBindings(void* ctx) {
    ScriptWorld& w = W(ctx);
    std::string why;
    if (w.SaveBindings(&why)) return 1;
    if (w.log) w.log(1, std::format("Input::SaveBindings: 書けませんでした: {}", why));
    return 0;
}
int ApiLoadBindings(void* ctx) {
    ScriptWorld& w = W(ctx);
    std::string why;
    if (w.LoadBindings(&why)) return 1;
    if (w.log && !why.empty()) w.log(1, std::format("Input::LoadBindings: 読めませんでした: {}", why));
    return 0;
}
int32_t ApiAnyPressed(void* ctx, int32_t player, float* direction) {
    const ScriptWorld& w = W(ctx);  // (キー設定が待つ間も読める: heldNow は渡す前のもの)
    const InputFrame& now = w.inputHeld ? w.heldNow : w.inputNow;
    const InputFrame& before = w.inputHeld ? w.heldBefore : w.inputBefore;
    return static_cast<int32_t>(AnyPressed(now, before, player, w.keyboardPlayer, direction));
}
uint32_t CopyText(const std::string& text, char* buf, uint32_t cap) {
    if (buf && cap > 0) {
        const size_t n = std::min<size_t>(text.size(), cap - 1);
        std::memcpy(buf, text.data(), n);
        buf[n] = '\0';
    }
    return static_cast<uint32_t>(text.size());
}
uint32_t ApiControlName(void*, int32_t control, char* buf, uint32_t cap) { return CopyText(ControlName(control), buf, cap); }
constexpr RmInputApi2 kInput2{&ApiInput2Down,    &ApiInput2Pressed, &ApiInput2Released, &ApiInput2Axis,   &ApiPadConnected,
                              &ApiVibrate,       &ApiBindingCount,  &ApiBinding,        &ApiSetBinding,   &ApiRemoveBinding,
                              &ApiResetBindings, &ApiSaveBindings,  &ApiLoadBindings,   &ApiAnyPressed,   &ApiControlName};

// 入力 バージョン 3: パッドの種類・ボタンの表示・プレイヤーとパッドの付け替え。
int32_t ApiPadKind(void* ctx, int32_t player) { return static_cast<int32_t>(PlayerPadKind(W(ctx).inputNow, player)); }
int32_t ApiShownPadKind(void* ctx, int32_t player) {
    const ScriptWorld& w = W(ctx);
    return static_cast<int32_t>(ShownKind(w.padStyle, PlayerPadKind(w.inputNow, player)));
}
uint32_t ApiControlLabel(void* ctx, int32_t control, int32_t player, char* buf, uint32_t cap) {
    const ScriptWorld& w = W(ctx);
    return CopyText(PlayerControlLabel(static_cast<InputControl>(control), w.inputNow, player, w.padStyle), buf, cap);
}
uint32_t ApiActionLabel(void* ctx, const char* name, int32_t player, char* buf, uint32_t cap) {
    const ScriptWorld& w = W(ctx);
    const InputAction* a = W(ctx).Action(name);
    return CopyText(a ? ActionLabel(*a, w.inputNow, player, w.padStyle) : std::string(), buf, cap);
}
int ApiSetPlayerPad(void* ctx, int32_t player, int32_t pad) {
    ScriptWorld& w = W(ctx);
    if (!SetPlayerPad(w.playerPad, player, pad)) return 0;
    w.ArrangeInput();  // (このフレームから: 前のフレームも同じ並びで比べる)
    return 1;
}
int32_t ApiPlayerPad(void* ctx, int32_t player) {
    const ScriptWorld& w = W(ctx);
    return player >= 0 && player < kPlayers ? w.playerPad[static_cast<size_t>(player)] : -1;
}
constexpr RmInputApi3 kInput3{kInput2, &ApiPadKind, &ApiShownPadKind, &ApiControlLabel, &ApiActionLabel, &ApiSetPlayerPad, &ApiPlayerPad};

// 入力 バージョン 4: キー設定の画面 (行 = アクションと向き、列 = キー / パッド。KeyConfig.h)。
int32_t ApiRowControl(void* ctx, const char* name, float direction, int32_t device) {
    const InputAction* a = W(ctx).Action(name);
    if (!a || (device != 0 && device != 1)) return 0;
    const int at = RowBindingIndex(*a, direction, static_cast<BindDevice>(device));
    return at >= 0 ? static_cast<int32_t>(a->bindings[static_cast<size_t>(at)].control) : 0;
}
int ApiSetRowControl(void* ctx, const char* name, float direction, int32_t device, int32_t control, float pressDirection) {
    if ((device != 0 && device != 1) || !std::isfinite(direction)) return 0;
    InputAction* a = PlayerAction(W(ctx), name);
    return a && SetRowBinding(*a, direction, static_cast<BindDevice>(device), AsButton(static_cast<InputControl>(control), pressDirection)) ? 1 : 0;
}
uint32_t ApiPlacesUsing(void* ctx, int32_t control, float pressDirection, uint32_t index, char* buf, uint32_t cap, float* direction) {
    const std::vector<BindingPlace> places = PlacesUsing(W(ctx).Actions(), AsButton(static_cast<InputControl>(control), pressDirection));
    if (index < places.size()) {
        CopyText(places[index].action, buf, cap);
        if (direction) *direction = places[index].direction;
    } else if (buf && cap > 0) {
        buf[0] = '\0';
    }
    return static_cast<uint32_t>(places.size());
}
void ApiHoldInput(void* ctx) { W(ctx).holdInput = 1; }  // (次のフレームを渡さない: ReadInput が inputHeld にする)
constexpr RmInputApi4 kInput4{kInput3, &ApiRowControl, &ApiSetRowControl, &ApiPlacesUsing, &ApiHoldInput};

// ゲーム画面上のマウス。
int ApiMousePosition(void* ctx, float out[2]) {
    const ScriptWorld& w = W(ctx);
    const Vec2 p = w.pointer.value_or(w.lastPointer);
    out[0] = p.x;
    out[1] = p.y;
    return w.pointer ? 1 : 0;
}
void ApiMouseDelta(void* ctx, float out[2]) {
    out[0] = W(ctx).pointerDelta.x;
    out[1] = W(ctx).pointerDelta.y;
}
float ApiMouseWheel(void* ctx) { return W(ctx).inputNow.wheel; }
void ApiScreenSize(void* ctx, float out[2]) {
    out[0] = W(ctx).screen.x;
    out[1] = W(ctx).screen.y;
}
constexpr RmMouseApi kMouse{&ApiMousePosition, &ApiMouseDelta, &ApiMouseWheel, &ApiScreenSize};
// カーソル (版 2): ホストが毎フレーム world の値を見て窓に当てる。
void ApiSetCursorVisible(void* ctx, int visible) { W(ctx).cursorVisible = visible != 0; }
void ApiSetCursorLocked(void* ctx, int locked) {
    ScriptWorld& w = W(ctx);
    w.cursorLocked = locked != 0;
    w.cursorReleased = false;  // (放されていたら閉じ込め直す)
}
int ApiCursorLocked(void* ctx) { return W(ctx).CursorLocked() ? 1 : 0; }
int ApiCursorVisible(void* ctx) { return W(ctx).cursorVisible ? 1 : 0; }
constexpr RmMouseApi2 kMouse2{kMouse, &ApiSetCursorVisible, &ApiSetCursorLocked, &ApiCursorLocked, &ApiCursorVisible};

// 時間。
float ApiTimeScale(void* ctx) { return W(ctx).timeScale; }
void ApiSetTimeScale(void* ctx, float scale) { W(ctx).timeScale = ClampTimeScale(scale); }
float ApiUnscaledDeltaTime(void* ctx) { return W(ctx).unscaledDt; }
double ApiUnscaledTime(void* ctx) { return W(ctx).unscaledTime; }
uint64_t ApiFrameCount(void* ctx) { return W(ctx).frame; }
constexpr RmTimeApi kTime{&ApiTimeScale, &ApiSetTimeScale, &ApiUnscaledDeltaTime, &ApiUnscaledTime, &ApiFrameCount};
// 物ごとの時間の速さとヒットストップ (版 2。LocalTime.h: シーンの PlayState に置く)。
void ApiSetLocalScale(void* ctx, RmEntityId e, float scale) {
    if (EntityOf(ctx, e)) LocalTimesOf(*W(ctx).scene).SetScale(static_cast<int>(e), scale);
}
float ApiLocalScale(void* ctx, RmEntityId e) {
    const ScriptWorld& w = W(ctx);
    const LocalTimes* t = w.scene && EntityOf(ctx, e) ? FindLocalTimes(*w.scene) : nullptr;
    return t ? t->OwnScale(static_cast<int>(e)) : 1.f;
}
float ApiEffectiveScale(void* ctx, RmEntityId e) {
    const ScriptWorld& w = W(ctx);
    if (!w.scene || !EntityOf(ctx, e)) return 1.f;
    return LocalTimeReader(*w.scene)(static_cast<int>(e));
}
void ApiHitStop(void* ctx, RmEntityId e, float seconds, float tremor, float cameraShake) {
    if (!EntityOf(ctx, e)) return;
    LocalTimes& t = LocalTimesOf(*W(ctx).scene);
    t.HitStop(static_cast<int>(e), seconds, tremor);
    if (seconds > 0) t.AskCameraShake(cameraShake, std::max(seconds, 0.15f));  // (揺れは止める間より少し長く: 短すぎると見えない)
}
float ApiHitStopLeft(void* ctx, RmEntityId e) {
    const ScriptWorld& w = W(ctx);
    const LocalTimes* t = w.scene && EntityOf(ctx, e) ? FindLocalTimes(*w.scene) : nullptr;
    return t ? t->StopLeft(static_cast<int>(e)) : 0.f;
}
constexpr RmTimeApi2 kTime2{kTime, &ApiSetLocalScale, &ApiLocalScale, &ApiEffectiveScale, &ApiHitStop, &ApiHitStopLeft};

// 乱数 (rm::Random の流れはエンジンの 1 本: リプレイが種を記録する) とリプレイ。
uint64_t ApiRandomNext(void* ctx) { return W(ctx).random.Next(); }
void ApiRandomSeed(void* ctx, uint64_t seed) { W(ctx).random.Seed(seed); }
constexpr RmRandomApi kRandom{&ApiRandomNext, &ApiRandomSeed};
int ApiReplayState(void* ctx) { return W(ctx).replayState; }
constexpr RmReplayApi kReplay{&ApiReplayState};

// コルーチン。
uint64_t ApiCoStart(void* ctx, void* frame, int (*resume)(void*, RmWait*), void (*destroy)(void*)) {
    return W(ctx).StartCoroutine(frame, resume, destroy);
}
void ApiCoStop(void* ctx, uint64_t id) { W(ctx).StopCoroutine(id); }
void ApiCoStopAll(void* ctx) {
    ScriptWorld& w = W(ctx);
    if (w.currentScript) w.StopCoroutinesOf(w.currentScript);
}
int ApiCoRunning(void* ctx, uint64_t id) { return W(ctx).CoroutineRunning(id) ? 1 : 0; }
constexpr RmCoroutinesApi kCoroutines{&ApiCoStart, &ApiCoStop, &ApiCoStopAll, &ApiCoRunning};

// イベント: 待たせておき、フレームの Tick の後に届ける (ScriptRunner::DeliverEvents)。
void ApiSendEvent(void* ctx, uint32_t scope, RmEntityId target, const char* name, double number, const char* text, uint64_t textLen,
                  RmEntityId entity) {
    ScriptWorld& w = W(ctx);
    if (!name || !*name || scope > 2) return;
    if (scope != 0 && !EntityOf(ctx, target)) return;  // (消えた相手に送った: 誰も受け取らない)
    if (w.events.size() >= 10000) {
        w.TellOnce("events:many", "rm::Events: 1 フレームに送るイベントが多すぎます (10000 個まで。OnEvent の中で送り合っていませんか)");
        return;
    }
    QueuedEvent q;
    q.name = name;
    q.sender = w.currentEntity;
    q.number = number;
    q.text = text ? std::string(text, static_cast<size_t>(textLen)) : std::string();
    q.entity = EntityOf(ctx, entity) ? static_cast<int>(entity) : 0;
    q.scope = scope;
    q.target = scope == 0 ? 0 : static_cast<int>(target);
    w.events.push_back(std::move(q));
}
constexpr RmEventsApi kEvents{&ApiSendEvent};

// エンティティ: タグ、レイヤー、子、親。
uint32_t ApiGetTag(void* ctx, RmEntityId e, char* buf, uint32_t cap) {
    const SceneEntity* x = EntityOf(ctx, e);
    return CopyText(x ? x->data.tag : std::string(), buf, cap);
}
void ApiSetTag(void* ctx, RmEntityId e, const char* tag) {
    if (SceneEntity* x = EntityOf(ctx, e)) x->data.tag = tag ? tag : "";
}
uint32_t ApiGetLayer(void* ctx, RmEntityId e, char* buf, uint32_t cap) {
    const SceneEntity* x = EntityOf(ctx, e);
    return CopyText(x ? x->data.layer : std::string(), buf, cap);
}
void ApiSetLayer(void* ctx, RmEntityId e, const char* layer) {
    if (SceneEntity* x = EntityOf(ctx, e)) x->data.layer = layer ? layer : "";
}
int32_t ApiLayerIndex(void* ctx, const char* name) {
    const ScriptWorld& w = W(ctx);
    static const std::vector<std::string> kNone;
    return LayerNumber(w.layers ? *w.layers : kNone, name ? name : "");
}
uint32_t ApiFindWithTag(void* ctx, const char* tag, RmEntityId* out, uint32_t cap) {
    ScriptWorld& w = W(ctx);
    if (!w.scene || !tag) return 0;
    uint32_t n = 0;
    for (const TreeEntry& t : w.scene->TreeOrder()) {
        if (t.entity->data.tag != tag) continue;
        if (out && n < cap) out[n] = static_cast<RmEntityId>(t.entity->data.id);
        ++n;
    }
    return n;
}
uint32_t ApiChildren(void* ctx, RmEntityId e, RmEntityId* out, uint32_t cap) {
    ScriptWorld& w = W(ctx);
    if (!w.scene || (e != 0 && !EntityOf(ctx, e))) return 0;
    const std::vector<int> kids = w.scene->Children(static_cast<int>(e));
    for (size_t i = 0; i < kids.size() && i < cap && out; ++i) out[i] = static_cast<RmEntityId>(kids[i]);
    return static_cast<uint32_t>(kids.size());
}
int ApiSetParent(void* ctx, RmEntityId e, RmEntityId parent, int keepWorld, int32_t index) {
    ScriptWorld& w = W(ctx);
    if (!EntityOf(ctx, e) || (parent != 0 && !EntityOf(ctx, parent))) return 0;
    const int id = static_cast<int>(e), to = static_cast<int>(parent);
    if (to != 0 && w.scene->IsUnder(to, id)) {
        w.TellOnce("parent-loop", "Entity::SetParent: 自分の下 (子や孫) を親にはできません");
        return 0;
    }
    if (keepWorld && w.registry) {
        for (const auto& c : w.registry->Contributions<PlaceInfo>(kPlacePoint)) {
            if (c.item->keepWorld) c.item->keepWorld(*w.scene, id, to);
        }
    }
    const int ids[] = {id};
    const size_t at = index < 0 ? Scene::kEnd : static_cast<size_t>(index);
    w.scene->Move(ids, to, at);  // (false: もうそこにある。何もしない)
    return 1;
}
void ApiSetName(void* ctx, RmEntityId e, const char* name) {
    if (SceneEntity* x = EntityOf(ctx, e)) x->data.name = name ? name : "";
}
constexpr RmEntityApi kEntity{&ApiGetTag,     &ApiSetTag,   &ApiGetLayer,  &ApiSetLayer, &ApiLayerIndex,
                              &ApiFindWithTag, &ApiChildren, &ApiSetParent, &ApiSetName};

// ゲーム自体: Game::Quit は終了を頼む (ホストはこのフレームの後でゲームを終える)。
void ApiQuit(void* ctx) { W(ctx).quitAsked = true; }
constexpr RmGameApi kGame{&ApiQuit};

// ゲーム 版 2: 演出つきのシーンの切り替え。スクリプトの数は信じない: 種類や向きは範囲の外ならやめて知らせ、数は欄の範囲に収める。
std::optional<SceneTransition> FromAbi(ScriptWorld& w, const RmTransition* t) {
    if (!t) return std::nullopt;
    if (t->size < sizeof(RmTransition)) {
        if (w.log) w.log(1, "Game::LoadScene: 演出の形が古いので、ゲームの既定の演出で切り替えます");
        return std::nullopt;
    }
    const auto inRange = [](int32_t v, int32_t last) { return v >= 0 && v <= last; };
    if (!inRange(t->kind, RM_TRANSITION_RULE_IMAGE) || !inRange(t->ease, static_cast<int32_t>(TransitionEase::Back)) || !inRange(t->shape, 1) ||
        !inRange(t->direction, static_cast<int32_t>(SlideDirection::Down))) {
        if (w.log) w.log(1, std::format("Game::LoadScene: 演出の種類 ({}) や向きが分からないので、ゲームの既定の演出で切り替えます", t->kind));
        return std::nullopt;
    }
    SceneTransition how;
    how.kind = static_cast<TransitionKind>(t->kind);
    how.seconds = t->seconds;
    how.color = Color{t->color[0], t->color[1], t->color[2], t->color[3]};
    how.ease = static_cast<TransitionEase>(t->ease);
    how.style = t->reveal ? TransitionStyle::Reveal : TransitionStyle::Curtain;
    how.angle = t->angle;
    how.shape = static_cast<IrisShape>(t->shape);
    how.direction = static_cast<SlideDirection>(t->direction);
    how.cell = t->cell;
    how.shardSize = t->shardSize;
    how.image.guid.assign(t->image, strnlen(t->image, sizeof(t->image)));
    how.softness = t->softness;
    return Sanitized(how);
}
int ApiLoadScene2(void* ctx, const char* name, const RmTransition* t) {
    const std::optional<SceneTransition> how = FromAbi(W(ctx), t);
    return LoadSceneNamed(ctx, name, how ? &*how : nullptr);
}
int ApiLoadSceneAt2(void* ctx, int32_t index, const RmTransition* t) {
    const std::optional<SceneTransition> how = FromAbi(W(ctx), t);
    return LoadSceneAt(ctx, index, how ? &*how : nullptr);
}
int ApiTransitioning(void* ctx) { return SceneBusy(W(ctx)) ? 1 : 0; }
constexpr RmGameApi2 kGame2{&ApiQuit, &ApiLoadScene2, &ApiLoadSceneAt2, &ApiTransitioning};

// ゲーム 版 3: シーンを裏で読む・重ねて読む・切り替えても残す (docs/SCENE_LOADING.md)。名前は一覧の名前 (LoadScene と同じ)。
std::optional<int> SceneNamed(ScriptWorld& w, const char* name, const char* what) {
    const std::string_view n = name ? name : "";
    if (const auto at = FindSceneByName(w.sceneNames, n)) return static_cast<int>(*at);
    w.TellOnce(std::format("scene:{}:{}", what, n), std::format("Game::{}(\"{}\"): そのシーンはゲームのシーンの一覧にありません (シーン パネルで足します)", what, n));
    return std::nullopt;
}
int ApiPreload(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    const auto at = SceneNamed(w, name, "Preload");
    if (!at || !w.loader) return 0;
    if (*at != w.sceneIndex) w.loader->Request(static_cast<size_t>(*at));
    return 1;
}
float ApiLoadProgress(void* ctx) { return SceneLoadProgress(W(ctx)); }
int ApiLoading(void* ctx) { return LoadingSceneIndex(W(ctx)) >= 0 ? 1 : 0; }
uint32_t ApiLoadingScene(void* ctx, char* buf, uint32_t cap) {
    const ScriptWorld& w = W(ctx);
    const int at = LoadingSceneIndex(w);
    static const std::string kNone;
    const std::string& name = at >= 0 && static_cast<size_t>(at) < w.sceneNames.size() ? w.sceneNames[static_cast<size_t>(at)] : kNone;
    if (buf && cap > 0) {
        const size_t n = std::min<size_t>(name.size(), cap - 1);
        std::memcpy(buf, name.data(), n);
        buf[n] = '\0';
    }
    return static_cast<uint32_t>(name.size());
}
int ApiAddScene(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    const auto at = SceneNamed(w, name, "AddScene");
    return at && AddScene(w, *at) ? 1 : 0;
}
int ApiRemoveScene(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    const auto at = SceneNamed(w, name, "RemoveScene");
    return at && w.scene && RemoveScene(*w.scene, w, *at) ? 1 : 0;
}
int ApiSceneAdded(void* ctx, const char* name) {
    ScriptWorld& w = W(ctx);
    const auto at = FindSceneByName(w.sceneNames, name ? name : "");
    return at && SceneAdded(w, static_cast<int>(*at)) ? 1 : 0;
}
int ApiKeep(void* ctx, RmEntityId e, int keep) {
    SceneEntity* x = EntityOf(ctx, e);
    if (!x) return 0;
    x->data.keep = keep != 0;  // (Play のシーンにだけ: 保存しない)
    return 1;
}
int ApiIsKept(void* ctx, RmEntityId e) {
    const ScriptWorld& w = W(ctx);
    return EntityOf(ctx, e) && IsKept(*w.scene, static_cast<int>(e)) ? 1 : 0;
}
constexpr RmGameApi3 kGame3{&ApiQuit,        &ApiLoadScene2, &ApiLoadSceneAt2, &ApiTransitioning, &ApiPreload,
                            &ApiLoadProgress, &ApiLoading,    &ApiLoadingScene,  &ApiAddScene,      &ApiRemoveScene,
                            &ApiSceneAdded,   &ApiKeep,       &ApiIsKept};

const void* ApiPart(void* ctx, const char* name, uint32_t version) {
    if (name && version == RM_PART_INPUT_VERSION && std::strcmp(name, RM_PART_INPUT) == 0) return &kInput;
    if (name && version == RM_PART_GLOBALS_VERSION && std::strcmp(name, RM_PART_GLOBALS) == 0) return &kGlobals;
    if (name && version == RM_PART_SAVE_VERSION && std::strcmp(name, RM_PART_SAVE) == 0) return &kSave;
    if (name && version == RM_PART_SAVE_VERSION2 && std::strcmp(name, RM_PART_SAVE) == 0) return &kSave2;
    if (name && version == RM_PART_GAME_VERSION && std::strcmp(name, RM_PART_GAME) == 0) return &kGame;
    if (name && version == RM_PART_GAME_VERSION2 && std::strcmp(name, RM_PART_GAME) == 0) return &kGame2;
    if (name && version == RM_PART_GAME_VERSION3 && std::strcmp(name, RM_PART_GAME) == 0) return &kGame3;
    if (name && version == RM_PART_INPUT_VERSION2 && std::strcmp(name, RM_PART_INPUT) == 0) return &kInput2;
    if (name && version == RM_PART_INPUT_VERSION3 && std::strcmp(name, RM_PART_INPUT) == 0) return &kInput3;
    if (name && version == RM_PART_INPUT_VERSION4 && std::strcmp(name, RM_PART_INPUT) == 0) return &kInput4;
    if (name && version == RM_PART_MOUSE_VERSION && std::strcmp(name, RM_PART_MOUSE) == 0) return &kMouse;
    if (name && version == RM_PART_MOUSE_VERSION2 && std::strcmp(name, RM_PART_MOUSE) == 0) return &kMouse2;
    if (name && version == RM_PART_TIME_VERSION && std::strcmp(name, RM_PART_TIME) == 0) return &kTime;
    if (name && version == RM_PART_TIME_VERSION2 && std::strcmp(name, RM_PART_TIME) == 0) return &kTime2;
    if (name && version == RM_PART_COROUTINES_VERSION && std::strcmp(name, RM_PART_COROUTINES) == 0) return &kCoroutines;
    if (name && version == RM_PART_EVENTS_VERSION && std::strcmp(name, RM_PART_EVENTS) == 0) return &kEvents;
    if (name && version == RM_PART_ENTITY_VERSION && std::strcmp(name, RM_PART_ENTITY) == 0) return &kEntity;
    if (name && version == RM_PART_OBJECT_VERSION && std::strcmp(name, RM_PART_OBJECT) == 0) return ScriptObjectTable();
    if (name && version == RM_PART_DEBUG_TEXT_VERSION && std::strcmp(name, RM_PART_DEBUG_TEXT) == 0) return ScriptDebugTextTable();
    if (name && version == RM_PART_RANDOM_VERSION && std::strcmp(name, RM_PART_RANDOM) == 0) return &kRandom;
    if (name && version == RM_PART_REPLAY_VERSION && std::strcmp(name, RM_PART_REPLAY) == 0) return &kReplay;
    if (name && version == RM_PART_GHOST_VERSION && std::strcmp(name, RM_PART_GHOST) == 0) return &GhostApi();
    return FindScriptApiPart(W(ctx).parts, name, version);
}

// エンティティと部品 (ABI 4)。
RmEntityId ApiSpawn(void* ctx, const char* name, RmEntityId parent) {
    ScriptWorld& w = W(ctx);
    if (!w.scene) return 0;
    const int under = EntityOf(ctx, parent) ? static_cast<int>(parent) : 0;
    return static_cast<RmEntityId>(w.scene->Create(name && *name ? name : "エンティティ", under));
}
RmEntityId ApiSpawnPrefab(void* ctx, const char* assetId, RmEntityId parent) {
    ScriptWorld& w = W(ctx);
    if (!w.scene || !assetId) return 0;
    const int under = EntityOf(ctx, parent) ? static_cast<int>(parent) : 0;
    reflect::Warnings warnings;
    const int made = SpawnPrefab(*w.scene, AssetRef{assetId}, under, w.prefab, warnings);
    for (const std::string& m : warnings) w.TellOnce("spawn:" + m, m);
    if (!made) w.TellOnce(std::string("prefab:") + assetId, std::format("rm::Spawn: Prefab ({}) がゲームにありません (消されたか、書き出しに入っていません)", assetId));
    return static_cast<RmEntityId>(made);
}
void ApiDestroy(void* ctx, RmEntityId e) {
    if (EntityOf(ctx, e)) W(ctx).destroyAsked.push_back(static_cast<int>(e));
}
const reflect::TypeDesc* ComponentType(const ScriptWorld& w, const char* typeName) {
    if (!w.scene || !typeName) return nullptr;
    for (const reflect::TypeDesc* t : w.scene->ComponentTypes()) {
        if (std::strcmp(t->name, typeName) == 0) return t;
    }
    return nullptr;
}
void* ApiAddComponent(void* ctx, RmEntityId e, const char* typeName) {
    ScriptWorld& w = W(ctx);
    SceneEntity* x = EntityOf(ctx, e);
    const reflect::TypeDesc* type = ComponentType(w, typeName);
    if (!x || !type) {
        if (x && typeName) w.TellOnce(std::string("add:") + typeName, std::format("Add: 部品「{}」はこのゲームにありません", typeName));
        return nullptr;
    }
    if (!w.scene->AllowsMultiple(type->name)) {
        if (Component* there = x->FindComponent(type->name)) return there->Known() ? there->value.Get() : nullptr;  // (多くても 1 つ: そこにあるもの)
    }
    if (!w.scene->AddComponent(x->data.id, *type)) return nullptr;
    Component* made = EntityOf(ctx, e)->FindComponent(type->name, EntityOf(ctx, e)->CountComponents(type->name) - 1);
    return made ? made->value.Get() : nullptr;
}
int ApiRemoveComponent(void* ctx, RmEntityId e, const char* typeName, uint32_t nth) {
    SceneEntity* x = EntityOf(ctx, e);
    Component* c = x && typeName ? x->FindComponent(typeName, nth) : nullptr;
    if (!c) return 0;
    W(ctx).removeAsked.push_back({x->data.id, c->value.Get()});
    return 1;
}
uint32_t ApiCountComponents(void* ctx, RmEntityId e, const char* typeName) {
    const SceneEntity* x = EntityOf(ctx, e);
    return x && typeName ? static_cast<uint32_t>(x->CountComponents(typeName)) : 0;
}

constexpr RmCoreApi kCore{&ApiLog,        &ApiDeltaTime,   &ApiTime,        &ApiFindByName,  &ApiExists,
                          &ApiIsActive,   &ApiSetActive,   &ApiGetName,     &ApiParent,      &ApiKeyDown,
                          &ApiKeyPressed, &ApiKeyReleased, &ApiCamera,      &ApiSetCamera,   &ApiGetScript,
                          &ApiLoadScene,  &ApiLoadSceneAt, &ApiSceneName,   &ApiSceneIndex,  &ApiSceneCount,
                          &ApiSpawn,      &ApiSpawnPrefab, &ApiDestroy,     &ApiAddComponent, &ApiRemoveComponent,
                          &ApiCountComponents};

// 全スクリプトの C++ の型。エンジンから見える範囲 (スクリプト自身の型は DLL の中にある)。
struct ScriptTag {};
const std::type_info& ScriptCppType() { return typeid(ScriptTag); }

bool KnownField(uint32_t type) { return type <= RmField_Asset; }

reflect::FieldType FieldTypeOf(uint32_t t) {
    switch (t) {
        case RmField_Bool: return reflect::FieldType::Bool;
        case RmField_Int: return reflect::FieldType::Int;
        case RmField_Float: return reflect::FieldType::Float;
        case RmField_String: return reflect::FieldType::String;
        case RmField_Vec2: return reflect::FieldType::Vec2;
        case RmField_Vec3: return reflect::FieldType::Vec3;
        case RmField_Color: return reflect::FieldType::Color;
        case RmField_Enum: return reflect::FieldType::Enum;
        case RmField_Struct: return reflect::FieldType::Struct;
        case RmField_List: return reflect::FieldType::Array;
        case RmField_Asset: return reflect::FieldType::AssetRef;
        default: return reflect::FieldType::EntityRef;
    }
}

const char* HookName(int hook) {
    switch (hook) {
        case RM_HOOK_BEGIN_PLAY: return "BeginPlay";
        case RM_HOOK_TICK: return "Tick";
        case RM_HOOK_RELOADED: return "OnReloaded";
        case RM_HOOK_HIT: return "OnHit";
        case RM_HOOK_TRIGGER_ENTER: return "OnTriggerEnter";
        case RM_HOOK_TRIGGER_EXIT: return "OnTriggerExit";
        case RM_HOOK_CLICK: return "OnClick";
        case RM_HOOK_EVENT: return "OnEvent";
        case RM_HOOK_COLLISION_EXIT: return "OnCollisionExit";
        case RM_HOOK_FIXED_UPDATE: return "OnFixedUpdate";
        default: return "EndPlay";
    }
}

// スクリプトのアセット欄: char guid[RM_ASSET_ID_SIZE]。ここで読み書きする (ただのバイト列)。
size_t AssetGet(const void*, const void* field, char* buf, size_t cap) {
    const char* g = static_cast<const char*>(field);
    const size_t n = strnlen(g, RM_ASSET_ID_SIZE - 1);
    if (buf && cap > 0) {
        const size_t k = std::min(n, cap - 1);
        std::memcpy(buf, g, k);
        buf[k] = '\0';
    }
    return n;
}
void AssetSet(const void*, void* field, const char* utf8, size_t len) {
    char* g = static_cast<char*>(field);
    const size_t n = std::min<size_t>(utf8 ? len : 0, RM_ASSET_ID_SIZE - 1);
    if (n > 0) std::memcpy(g, utf8, n);
    std::memset(g + n, 0, RM_ASSET_ID_SIZE - n);
}

// `fields` (スクリプトや構造体の) の欄が使えない理由。`seen`: もう調べた構造体。
std::string FieldsProblem(const RmFieldDesc* fields, uint32_t count, std::unordered_set<const RmStructDesc*>& seen, int depth) {
    if (count > 0 && !fields) return "欄の一覧が空です";
    if (depth > 16) return "構造体の入れ子が深すぎます";
    auto element = [&](uint32_t type, const RmFieldDesc& f) -> std::string {
        if (type == RmField_Enum && (!f.enumDesc || !f.enumDesc->get || !f.enumDesc->set || (f.enumDesc->itemCount > 0 && !f.enumDesc->items))) {
            return std::format("欄 {} の列挙の説明がありません", f.name);
        }
        if (type == RmField_Struct) {
            const RmStructDesc* s = f.structDesc;
            if (!s || !s->name || s->size == 0 || !s->construct || !s->destruct || !s->copy) return std::format("欄 {} の構造体の説明がありません", f.name);
            if (s->align > 16) return std::format("構造体 {} は alignas が大きすぎます (16 まで)", s->name);
            if (seen.insert(s).second) {
                if (std::string why = FieldsProblem(s->fields, s->fieldCount, seen, depth + 1); !why.empty()) return why;
            }
        }
        return {};
    };
    for (uint32_t i = 0; i < count; ++i) {
        const RmFieldDesc& f = fields[i];
        if (!f.name || !f.access || !KnownField(f.type)) return "この版のエンジンが知らない欄があります";
        if (f.type == RmField_List) {
            if (!f.list || !f.list->size || !f.list->resize || !f.list->at || !KnownField(f.list->element) || f.list->element == RmField_List) {
                return std::format("欄 {} の一覧の説明がありません", f.name);
            }
            if (std::string why = element(f.list->element, f); !why.empty()) return why;
        } else if (std::string why = element(f.type, f); !why.empty()) {
            return why;
        }
    }
    return {};
}

const reflect::TypeDesc* StructOf(ScriptType& t, const RmStructDesc* s);
const reflect::EnumDesc* EnumOf(ScriptType& t, const RmEnumDesc* e);

// 欄の値 (またはリストの要素の値: `type` は要素の型)。
reflect::ValueType ValueOf(ScriptType& t, uint32_t type, const RmFieldDesc& in) {
    reflect::ValueType v{FieldTypeOf(type), nullptr, nullptr};
    if (type == RmField_Struct) v.structType = StructOf(t, in.structDesc);
    if (type == RmField_Enum) v.enumType = EnumOf(t, in.enumDesc);
    return v;
}

reflect::FieldDesc MakeField(ScriptType& t, const RmFieldDesc& in) {
    reflect::FieldDesc fd{};
    fd.name = in.name;
    fd.access = in.access;
    fd.transient = (in.flags & RmFieldFlag_Transient) != 0;
    fd.edit = (in.flags & RmFieldFlag_Edit) != 0;
    fd.readOnly = (in.flags & RmFieldFlag_ReadOnly) != 0;
    fd.label = in.label;
    fd.tooltip = in.tooltip;
    fd.hasMin = (in.flags & RmFieldFlag_HasMin) != 0;
    fd.hasMax = (in.flags & RmFieldFlag_HasMax) != 0;
    fd.hasStep = (in.flags & RmFieldFlag_HasStep) != 0;
    fd.min = in.min;
    fd.max = in.max;
    fd.step = in.step;
    fd.line = in.line;
    const uint32_t base = in.type == RmField_List ? in.list->element : in.type;
    if (in.type == RmField_List) {
        auto ops = std::make_unique<reflect::ArrayOps>();
        ops->element = ValueOf(t, base, in);
        ops->size = in.list->size;  // (DLL のもの: vector のメモリは DLL が持つ)
        ops->resize = in.list->resize;
        ops->at = in.list->at;
        fd.value = {reflect::FieldType::Array, nullptr, nullptr};
        fd.array = ops.get();
        t.lists.push_back(std::move(ops));
    } else {
        fd.value = ValueOf(t, base, in);
    }
    // 文字: std::string は DLL を通してだけ。アセットの id はただのバイト列で。
    if (base == RmField_String) fd.stringAccess = &t.strings;
    if (base == RmField_Asset) {
        fd.stringAccess = &t.assets;
        fd.assetKinds = in.assetKinds && *in.assetKinds ? in.assetKinds : nullptr;
    }
    return fd;
}

// --- ガード付きの構築 / 破棄 / コピー ----------------------------------------------------------
// TypeDesc の構築 / 破棄 / コピーは、核が呼ぶただの関数ポインターだ (シーンがスクリプトを足す、消す、
// Play のためにシーンをコピーする場面)。スクリプトの型では、固定のプールにある代役がそれぞれ DLL 自身の
// 関数を __try の中で呼ぶ (ScriptGuard.cpp)。そこで落ちても (null ポインターを読む初期値や、例外を
// 投げる破棄) 知らせたうえで、そのオブジェクトはゼロのままにする。おかしくなるのはそのオブジェクトだけで、
// エディターやゲームではない (2026-11-19)。プールが一杯のときは、DLL 自身の関数をガード無しで使う。
struct GuardSlot {
    void (*construct)(void*) = nullptr;
    void (*destruct)(void*) = nullptr;
    void (*copy)(void*, const void*) = nullptr;
    size_t size = 0;
    const char* name = "";
    bool used = false;
};
constexpr size_t kGuardSlots = 512;
GuardSlot g_guards[kGuardSlots];
std::mutex g_guardsMutex;

void TellGuardCrash(const char* what, const char* name, unsigned long code) {
    log::Error("スクリプト「{}」の{}で例外が起きました: {}。その物は空のまま動きます", name, what, ScriptFaultText(code));
}
template <size_t N>
void GuardedConstruct(void* p) {
    const GuardSlot& s = g_guards[N];
    if (const unsigned long code = CallScriptConstruct(s.construct, p); code != 0) {
        std::memset(p, 0, s.size);
        TellGuardCrash("初めの値 (作るとき)", s.name, code);
    }
}
template <size_t N>
void GuardedDestruct(void* p) {
    const GuardSlot& s = g_guards[N];
    if (const unsigned long code = CallScriptDestruct(s.destruct, p); code != 0) TellGuardCrash("後片付け (消すとき)", s.name, code);
}
template <size_t N>
void GuardedCopy(void* dst, const void* src) {
    const GuardSlot& s = g_guards[N];
    if (const unsigned long code = CallScriptCopy(s.copy, dst, src); code != 0) {
        std::memset(dst, 0, s.size);
        TellGuardCrash("写し (Play を始めるときなど)", s.name, code);
    }
}
template <size_t... I>
constexpr std::array<void (*)(void*), sizeof...(I)> Constructs(std::index_sequence<I...>) { return {&GuardedConstruct<I>...}; }
template <size_t... I>
constexpr std::array<void (*)(void*), sizeof...(I)> Destructs(std::index_sequence<I...>) { return {&GuardedDestruct<I>...}; }
template <size_t... I>
constexpr std::array<void (*)(void*, const void*), sizeof...(I)> Copies(std::index_sequence<I...>) { return {&GuardedCopy<I>...}; }
constexpr auto kConstructs = Constructs(std::make_index_sequence<kGuardSlots>{});
constexpr auto kDestructs = Destructs(std::make_index_sequence<kGuardSlots>{});
constexpr auto kCopies = Copies(std::make_index_sequence<kGuardSlots>{});

// `desc` の関数をガード付きの代役に替える (`t` に持ち、`t` と一緒に返す)。
void Guard(ScriptType& t, reflect::TypeDesc& desc) {
    std::lock_guard lock(g_guardsMutex);
    for (size_t i = 0; i < kGuardSlots; ++i) {
        if (g_guards[i].used) continue;
        g_guards[i] = {desc.construct, desc.destruct, desc.copy, desc.size, desc.name, true};
        desc.construct = kConstructs[i];
        desc.destruct = kDestructs[i];
        desc.copy = kCopies[i];
        t.guards.push_back(i);
        return;
    }
}

const reflect::TypeDesc* StructOf(ScriptType& t, const RmStructDesc* s) {
    if (auto it = t.structs.find(s); it != t.structs.end()) return &it->second->desc;
    auto n = std::make_unique<ScriptType::Nested>();
    ScriptType::Nested* at = n.get();
    t.structs.emplace(s, std::move(n));  // 先に入れる: 自分自身のリストを持つ構造体がこれを見つけられるように
    for (uint32_t f = 0; f < s->fieldCount; ++f) at->fields.push_back(MakeField(t, s->fields[f]));
    at->desc = reflect::TypeDesc{s->name,
                                 s->label && *s->label ? s->label : s->name,
                                 reflect::TypeKind::Struct,
                                 static_cast<size_t>(s->size),
                                 std::span<const reflect::FieldDesc>(at->fields),
                                 s->construct,
                                 s->destruct,
                                 s->copy,
                                 &ScriptCppType,
                                 ""};
    Guard(t, at->desc);
    return &at->desc;
}

const reflect::EnumDesc* EnumOf(ScriptType& t, const RmEnumDesc* e) {
    if (auto it = t.enums.find(e); it != t.enums.end()) return &it->second->desc;
    auto n = std::make_unique<ScriptType::EnumType>();
    for (uint32_t i = 0; i < e->itemCount; ++i) {
        const RmEnumItem& it = e->items[i];
        n->items.push_back({it.name, it.label ? it.label : it.name, it.value});
    }
    n->desc = reflect::EnumDesc{e->name, std::span<const reflect::EnumItem>(n->items), e->get, e->set, &ScriptCppType};
    const reflect::EnumDesc* out = &n->desc;
    t.enums.emplace(e, std::move(n));
    return out;
}

}  // namespace

// モジュールの init。ガード付き (ScriptGuard.cpp)。
unsigned long CallModuleInit(RmModuleInitFn init, const RmApi* api, uint32_t abi, const RmModule** out);

void ScriptWorld::ReadInput() {
    rawBefore = rawNow;
    rawNow = readInput ? readInput() : InputFrame{};
    inputHeld = holdInput > 0;  // (キー設定が待っている: 前のフレームで HoldInput が呼ばれた)
    if (holdInput > 0) --holdInput;
    ArrangeInput();
    StepToggles();
}

void ScriptWorld::StartInput() {
    rawNow = readInput ? readInput() : InputFrame{};
    rawBefore = rawNow;
    holdInput = 0;
    inputHeld = false;
    ArrangeInput();
}

void ScriptWorld::ArrangeInput() {
    inputNow = rawNow;
    inputBefore = rawBefore;
    for (InputFrame* f : {&inputNow, &inputBefore}) {
        ArrangePlayers(*f, playerPad);
        f->confirm = confirm;
        if (keyboardTaken) ReleaseKeyboard(*f);  // (デバッグコンソールが打っている間: ゲームにはキーが届かない)
    }
    heldNow = inputNow;
    heldBefore = inputBefore;
    if (inputHeld || photoTaken) {  // (キー設定が押されるのを待っている・フォトモード: ゲームにも UI にも届かない。待つ物は heldNow を読む)
        ReleaseEverything(inputNow);
        ReleaseEverything(inputBefore);
    }
}

namespace {
std::string ToggleKey(const std::string& name, int player) { return name + "\n" + std::to_string(player); }
}  // namespace

void ScriptWorld::StepToggles() {
    const std::vector<std::string>& names = ToggleActions();
    if (names.empty()) {
        toggles.clear();
        return;
    }
    std::unordered_map<std::string, ToggleLatch> next;
    for (const std::string& name : names) {
        // (ゲームの設定のもの。無ければ後から標準に足したもの: Run を足す前に作ったゲーム)
        const InputAction* found = FindAction(Actions(), name);
        if (!found) found = ActionOrStandard({}, name);
        if (!found || !IsToggled(*found, names)) continue;
        const InputAction& a = *found;
        for (int player = -1; player < kPlayers; ++player) {
            const std::string key = ToggleKey(a.name, player);
            ToggleLatch t;
            if (const auto it = toggles.find(key); it != toggles.end()) t = it->second;
            const bool down = player < 0 ? EvaluateAction(a, inputNow).down : EvaluateAction(a, inputNow, player, keyboardPlayer).down;
            StepToggle(t, down);
            next.emplace(key, t);
        }
    }
    toggles = std::move(next);
}

const ToggleLatch* ScriptWorld::Toggle(const InputAction& a, int player) const {
    if (toggles.empty() || !a.toggleable) return nullptr;
    const auto it = toggles.find(ToggleKey(a.name, player < 0 ? -1 : player));
    return it == toggles.end() ? nullptr : &it->second;
}

void ScriptWorld::SetPointer(std::optional<Vec2> at, Vec2 screenSize, std::optional<Vec2> lockedDelta) {
    screen = screenSize;
    pointerDelta = lockedDelta ? *lockedDelta : at && pointer ? Vec2{at->x - pointer->x, at->y - pointer->y} : Vec2{0, 0};
    if (pointer) lastPointer = *pointer;
    pointer = at;
    if (at) lastPointer = *at;
}

const std::vector<InputAction>& ScriptWorld::Actions() const {
    static const std::vector<InputAction> kNone;
    if (playerActions) return *playerActions;
    return actions ? *actions : kNone;
}

std::filesystem::path ScriptWorld::BindingsFile() const { return saveFolder.empty() ? std::filesystem::path() : saveFolder / kBindingsFileName; }

bool ScriptWorld::LoadBindings(std::string* why) {
    const std::filesystem::path file = BindingsFile();
    std::error_code ec;
    if (file.empty() || !std::filesystem::is_regular_file(file, ec)) {
        playerActions.reset();  // (保存が無い: ゲーム設定のもの)
        return false;
    }
    const auto bytes = platform::ReadFileBytes(file, why);
    const auto doc = bytes ? json::Parse(*bytes) : std::nullopt;
    if (!doc || doc->Get("kind").AsString() != kBindingsKind) {
        if (why && bytes) *why = "input.json が壊れています";
        return false;
    }
    playerActions = BindingsFromJson(actions ? std::span<const InputAction>(*actions) : std::span<const InputAction>(), *doc);
    return true;
}

bool ScriptWorld::SaveBindings(std::string* why) {
    const std::filesystem::path file = BindingsFile();
    if (file.empty()) {
        if (why) *why = "保存する場所がありません";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(saveFolder, ec);
    return platform::WriteFileAtomic(file, json::Write(BindingsToJson(Actions())), why);
}

bool ScriptWorld::StartOptions(const GameSettings& settings, std::string* why) {
    options.Start(registry ? PlayerOptionGroups(*registry) : std::vector<const PlayerOptionGroup*>(), &settings);
    if (LoadPlayerOptions(options, saveFolder, why)) return true;
    options.Start(registry ? PlayerOptionGroups(*registry) : std::vector<const PlayerOptionGroup*>(), &settings);  // (壊れた物は使わない)
    return false;
}

bool ScriptWorld::SaveOptions(std::string* why) const { return SavePlayerOptions(options, saveFolder, why); }

bool ScriptWorld::SaveOption(std::string_view group, std::string_view field, std::string* why) const {
    const auto value = options.Field(group, field);
    PlayerOptions file;
    file.Start(registry ? PlayerOptionGroups(*registry) : std::vector<const PlayerOptionGroup*>(), options.Settings());
    return value && LoadPlayerOptions(file, saveFolder, why) && file.SetField(group, field, *value) && SavePlayerOptions(file, saveFolder, why);
}

namespace {
// コルーチンを次の待ちまで進める (その間に動いているのは、持ち主のスクリプト)。
void RunCoroutine(ScriptWorld& w, CoroutineSlot& slot) {
    const void* script = std::exchange(w.currentScript, slot.owner);
    const int entity = std::exchange(w.currentEntity, slot.ownerEntity);
    slot.running = true;
    RmWait next{};
    int alive = 0;
    const void* frame = slot.frame;
    auto destroy = slot.destroy;
    const uint64_t id = slot.id;
    const unsigned long code = CallCoroutineResume(slot.resume, slot.frame, &next, &alive);
    w.currentScript = script;
    w.currentEntity = entity;
    // (その間にリストが伸びたかもしれない: 場所を探し直す)
    CoroutineSlot* s = nullptr;
    for (CoroutineSlot& c : w.coroutines) {
        if (c.id == id) s = &c;
    }
    if (code != 0) {
        if (w.log) w.log(2, std::format("コルーチンが止まりました: {}。このコルーチンだけを止めます", ScriptFaultText(code)));
        if (s) {
            s->dead = true;
            s->running = false;
        }
        return;  // (フレームはそのままにする: 壊れているかもしれない)
    }
    if (!s) return;
    s->running = false;
    if (!alive || s->dead) {
        s->dead = true;
        CallCoroutineDestroy(destroy, const_cast<void*>(frame));
        return;
    }
    s->wait = next;
    s->waitFrom = w.frame;
    // このフレームの Tick の後に始まる待ちは、フレームの終わりから数える。
    const double scaled = w.time + (w.inCoroutinePass ? w.dt : 0.0);
    const double real = w.unscaledTime + (w.inCoroutinePass ? w.unscaledDt : 0.0);
    s->until = (next.kind == RmWait_RealSeconds ? real : scaled) + std::max(0.0, next.seconds);
}
}  // namespace

uint64_t ScriptWorld::StartCoroutine(void* coFrame, int (*resume)(void*, RmWait*), void (*destroy)(void*)) {
    if (!coFrame || !resume || !destroy) return 0;
    if (coroutines.size() >= 100000) {
        TellOnce("coroutines:many", "rm::StartCoroutine: コルーチンが多すぎます (100000 個まで)");
        CallCoroutineDestroy(destroy, coFrame);
        return 0;
    }
    CoroutineSlot slot;
    slot.id = nextCoroutine++;
    slot.frame = coFrame;
    slot.resume = resume;
    slot.destroy = destroy;
    slot.owner = currentScript;
    slot.ownerEntity = currentEntity;
    coroutines.push_back(slot);
    RunCoroutine(*this, coroutines.back());
    for (const CoroutineSlot& c : coroutines) {
        if (c.id == slot.id) return c.dead ? 0 : slot.id;
    }
    return 0;
}

void ScriptWorld::StopCoroutine(uint64_t id) {
    for (CoroutineSlot& c : coroutines) {
        if (c.id != id || c.dead) continue;
        c.dead = true;
        if (!c.running) CallCoroutineDestroy(c.destroy, c.frame);  // (動いている最中: 戻ってきたときに解放する)
    }
}

void ScriptWorld::StopCoroutinesOf(const void* owner) {
    if (!owner) return;
    for (CoroutineSlot& c : coroutines) {
        if (c.owner != owner || c.dead) continue;
        c.dead = true;
        if (!c.running) CallCoroutineDestroy(c.destroy, c.frame);
    }
    if (!inCoroutinePass) std::erase_if(coroutines, [](const CoroutineSlot& c) { return c.dead && !c.running; });
}

void ScriptWorld::ScriptEnded(const void* script) {
    if (!script) return;
    StopCoroutinesOf(script);
    const std::vector<ScriptEndWatch> watches = scriptEndWatches;  // (知らせた先が見張りを外してもよい)
    for (const ScriptEndWatch& w : watches) w.ended(w.who, script);
}

void ScriptWorld::AllScriptsEnded() {
    ClearCoroutines();
    dataCache.reset();  // (データの値は DLL の型の物: DLL を外す前に消す)
    const std::vector<ScriptEndWatch> watches = scriptEndWatches;
    for (const ScriptEndWatch& w : watches) w.ended(w.who, nullptr);
}

void ScriptWorld::WatchScriptEnd(void* who, void (*ended)(void* who, const void* script)) {
    if (!who || !ended) return;
    UnwatchScriptEnd(who);
    scriptEndWatches.push_back({who, ended});
}

void ScriptWorld::UnwatchScriptEnd(void* who) {
    std::erase_if(scriptEndWatches, [&](const ScriptEndWatch& w) { return w.who == who; });
}

float ClampTimeScale(float scale) { return std::isfinite(scale) ? std::clamp(scale, 0.0f, 100.0f) : 1.0f; }

void ScriptWorld::ClearCoroutines() {
    for (CoroutineSlot& c : coroutines) {
        if (!c.dead) CallCoroutineDestroy(c.destroy, c.frame);
    }
    coroutines.clear();
}

bool ScriptWorld::CoroutineRunning(uint64_t id) const {
    for (const CoroutineSlot& c : coroutines) {
        if (c.id == id) return !c.dead;
    }
    return false;
}

void ScriptWorld::ResumeCoroutines() {
    inCoroutinePass = true;
    const double scaled = time + dt, real = unscaledTime + unscaledDt;
    // (今あるものだけ: 途中で始まったものはもう動いた)
    std::vector<uint64_t> ids;
    for (const CoroutineSlot& c : coroutines) ids.push_back(c.id);
    for (const uint64_t id : ids) {
        CoroutineSlot* s = nullptr;
        for (CoroutineSlot& c : coroutines) {
            if (c.id == id) s = &c;
        }
        if (!s || s->dead || s->waitFrom >= frame) continue;
        bool ready = false;
        switch (s->wait.kind) {
            case RmWait_Seconds: ready = scaled >= s->until; break;
            case RmWait_RealSeconds: ready = real >= s->until; break;
            case RmWait_Coroutine: ready = !CoroutineRunning(s->wait.coroutine); break;
            default: ready = frame >= s->waitFrom + std::max<uint32_t>(1, s->wait.frames); break;
        }
        if (ready) RunCoroutine(*this, *s);
    }
    inCoroutinePass = false;
    std::erase_if(coroutines, [](const CoroutineSlot& c) { return c.dead && !c.running; });
}

GlobalValue* ScriptWorld::Global(const char* name) {
    if (!name) return nullptr;
    if (GlobalValue* g = globals.Find(name)) return g;
    TellOnce(std::string("global:") + name, std::format("グローバル変数「{}」はゲームの設定の「グローバル変数」にありません", name));
    return nullptr;
}

void ScriptWorld::TellOnce(const std::string& key, std::string_view text) {
    if (told.insert(key).second && log) log(1, text);
}

const InputAction* ScriptWorld::Action(const char* name) {
    if (!name) return nullptr;
    if (const InputAction* a = FindAction(Actions(), name)) return a;  // (プレイヤーの割り当て。変えたとき)
    // 後から標準に足したアクション (簡易移動・簡易カメラの Run / LookX / LookY): それより前に作ったゲームの設定には
    // 無いので、標準の割り当てで読む (知らせない)。
    if (actions) {
        for (const char* later : {"Run", "LookX", "LookY"}) {
            if (std::strcmp(name, later) == 0) return ActionOrStandard({}, name);
        }
    }
    if (told.insert(std::string("input:") + name).second && log) {
        log(1, std::format("入力のアクション「{}」はゲームの設定の「入力」にありません (いつも押されていない扱いです)", name));
    }
    return nullptr;
}

RmApi MakeScriptApi(ScriptWorld& world) {
    RmApi api{};
    api.abi = RM_ABI_VERSION;
    api.ctx = &world;
    api.core = &kCore;
    api.part = &ApiPart;
    return api;
}

const void* FindScriptApiPart(std::span<const ScriptApiPart> parts, const char* name, uint32_t version) {
    if (!name) return nullptr;
    for (const ScriptApiPart& p : parts) {
        if (p.version == version && std::strcmp(p.name, name) == 0) return p.table;
    }
    return nullptr;
}

std::vector<ScriptApiPart> ScriptApiParts(const RuntimeRegistry& registry) {
    std::vector<ScriptApiPart> out;
    for (const auto& c : registry.Contributions<ScriptApiPart>(kScriptApiPoint)) out.push_back(*c.item);
    return out;
}

std::vector<BuiltinScripts> BuiltinScriptsOf(const RuntimeRegistry& registry) {
    std::vector<BuiltinScripts> out;
    for (const auto& c : registry.Contributions<BuiltinScriptsInfo>(kBuiltinScriptsPoint)) out.push_back({c.item, c.plugin});
    return out;
}

std::vector<std::pair<std::string, PluginId>> BuiltinScriptNames(std::span<const BuiltinScripts> builtins) {
    std::vector<std::pair<std::string, PluginId>> out;
    for (const BuiltinScripts& b : builtins) {
        const RmModule* m = b.info && b.info->module ? b.info->module(nullptr) : nullptr;
        if (!m) continue;
        for (uint32_t i = 0; i < m->scriptCount; ++i) {
            if (m->scripts[i].name) out.push_back({m->scripts[i].name, b.plugin});
        }
    }
    return out;
}

std::string CheckModule(const RmModule* m, uint32_t engineAbi, bool engineDebug) {
    if (!m) return "スクリプトの DLL がスクリプトを返しませんでした (RmModuleInit)。エンジンと RM.h の版が違うかもしれません。ビルドし直してください";
    if (m->abi != engineAbi) {
        return std::format("スクリプトの DLL の版 ({}) がエンジン ({}) と違います。ビルドし直してください", m->abi, engineAbi);
    }
    if (((m->flags & RmModuleFlag_Debug) != 0) != engineDebug) {
        return engineDebug ? "スクリプトの DLL が Release でビルドされています。このエンジン (Debug) ではビルドし直してから使います"
                           : "スクリプトの DLL が Debug でビルドされています。このエンジン (Release) ではビルドし直してから使います";
    }
    if (!m->stringGet || !m->stringSet) return "スクリプトの DLL に文字の欄を読み書きする関数がありません。ビルドし直してください";
    if (m->scriptCount > 0 && !m->scripts) return "スクリプトの DLL のスクリプトの一覧が空です";
    std::unordered_set<std::string> names;
    for (uint32_t i = 0; i < m->scriptCount; ++i) {
        const RmScriptDesc& s = m->scripts[i];
        if (!s.name || !*s.name) return "名前の無いスクリプトがあります";
        if (!names.insert(s.name).second) return std::format("スクリプト「{}」が 2 つあります", s.name);
        if (s.size == 0 || !s.construct || !s.destruct || !s.copy) return std::format("スクリプト「{}」の作り方がありません", s.name);
        if (s.align > 16) return std::format("スクリプト「{}」は alignas が大きすぎます (16 まで)", s.name);
        if (s.fieldCount > 0 && !s.fields) return std::format("スクリプト「{}」の欄の一覧が空です", s.name);
        std::unordered_set<const RmStructDesc*> seen;
        if (std::string why = FieldsProblem(s.fields, s.fieldCount, seen, 0); !why.empty()) {
            return std::format("スクリプト「{}」: {}", s.name, why);
        }
    }
    return {};
}

std::vector<std::unique_ptr<ScriptType>> MakeScriptTypes(const RmModule& m) {
    std::vector<std::unique_ptr<ScriptType>> out;
    for (uint32_t i = 0; i < m.scriptCount; ++i) {
        const RmScriptDesc& s = m.scripts[i];
        auto t = std::make_unique<ScriptType>();
        t->script = &s;
        // 文字列: DLL を通してだけ (メモリは DLL の C ランタイムが持つ)。
        t->strings.ctx = &m;
        t->strings.get = [](const void* ctx, const void* field, char* buf, size_t cap) -> size_t {
            return static_cast<size_t>(static_cast<const RmModule*>(ctx)->stringGet(field, buf, cap));
        };
        t->strings.set = [](const void* ctx, void* field, const char* utf8, size_t len) {
            static_cast<const RmModule*>(ctx)->stringSet(field, utf8, len);
        };
        t->assets = {nullptr, &AssetGet, &AssetSet};
        for (uint32_t f = 0; f < s.fieldCount; ++f) t->fields.push_back(MakeField(*t, s.fields[f]));
        t->desc = reflect::TypeDesc{s.name,
                                    s.label && *s.label ? s.label : s.name,
                                    reflect::TypeKind::Script,
                                    static_cast<size_t>(s.size),
                                    std::span<const reflect::FieldDesc>(t->fields),
                                    s.construct,
                                    s.destruct,
                                    s.copy,
                                    &ScriptCppType,
                                    s.header ? s.header : ""};
        Guard(*t, t->desc);
        out.push_back(std::move(t));
    }
    return out;
}

std::unique_ptr<ScriptType> MakeDataTypes(const RmModule& m, std::span<const RmStructDesc* const> structs, std::vector<DataTypeInfo>* out,
                                          std::vector<std::string>* problems) {
    auto t = std::make_unique<ScriptType>();
    t->strings.ctx = &m;
    t->strings.get = [](const void* ctx, const void* field, char* buf, size_t cap) -> size_t {
        return static_cast<size_t>(static_cast<const RmModule*>(ctx)->stringGet(field, buf, cap));
    };
    t->strings.set = [](const void* ctx, void* field, const char* utf8, size_t len) {
        static_cast<const RmModule*>(ctx)->stringSet(field, utf8, len);
    };
    t->assets = {nullptr, &AssetGet, &AssetSet};
    for (const RmStructDesc* s : structs) {
        if (!s || !s->name || !s->construct || !s->destruct || !s->copy) continue;
        std::unordered_set<const RmStructDesc*> seen{s};
        std::string why = s->align > 16 ? std::string("アラインメントが厳しすぎます") : FieldsProblem(s->fields, s->fieldCount, seen, 1);
        if (!why.empty()) {
            if (problems) problems->push_back(std::format("データの型 {}: {}", s->name, why));
            continue;
        }
        const reflect::TypeDesc* desc = StructOf(*t, s);
        if (out) out->push_back({s->name, s->label && *s->label ? s->label : s->name, desc});
    }
    return t;
}

ScriptType::~ScriptType() {
    std::lock_guard lock(g_guardsMutex);
    for (const size_t i : guards) g_guards[i].used = false;
}

bool ScriptModule::Load(const std::filesystem::path& dll, const RmApi& api, std::string* why) {
    Unload();
    auto fail = [&](std::string msg) {
        if (why) *why = std::move(msg);
        Unload();
        return false;
    };
    HMODULE h = LoadLibraryW(dll.c_str());
    if (!h) return fail(std::format("スクリプトの DLL ({}) を読めませんでした (エラー {})", PathToUtf8(dll.filename()), GetLastError()));
    library_ = h;
    path_ = dll;
    const auto init = reinterpret_cast<RmModuleInitFn>(reinterpret_cast<void*>(GetProcAddress(h, "RmModuleInit")));
    if (!init) return fail("スクリプトの DLL に RmModuleInit がありません (RM Engine のスクリプトの DLL ではありません)");
    const RmModule* m = nullptr;
    if (const unsigned long code = CallModuleInit(init, &api, RM_ABI_VERSION, &m); code != 0) {
        return fail(std::format("スクリプトの DLL を始めるところで止まりました: {}", ScriptFaultText(code)));
    }
    if (std::string problem = CheckModule(m); !problem.empty()) return fail(problem);
    module_ = m;
    types_ = MakeScriptTypes(*m);
    // データのアセットになれる型 (RmDataTypes。前の DLL には無い: 型なし)。
    if (const auto list = reinterpret_cast<RmDataTypesFn>(reinterpret_cast<void*>(GetProcAddress(h, "RmDataTypes")))) {
        uint32_t n = 0;
        const RmStructDesc* const* structs = list(&n);
        AdoptData(std::span<const RmStructDesc* const>(structs, structs ? n : 0));
    }
    return true;
}

void ScriptModule::AdoptData(std::span<const RmStructDesc* const> structs) {
    dataTypes_.clear();
    dataOwner_.reset();
    dataProblems_.clear();
    if (!module_) return;
    std::vector<std::string> problems;
    dataOwner_ = MakeDataTypes(*module_, structs, &dataTypes_, &problems);
    for (const std::string& p : problems) dataProblems_.push_back(p);
}

const reflect::TypeDesc* ScriptModule::FindDataType(std::string_view name) const {
    for (const DataTypeInfo& d : dataTypes_) {
        if (d.name == name) return d.type;
    }
    return nullptr;
}

void ScriptModule::Unload() {
    dataTypes_.clear();
    dataOwner_.reset();
    dataProblems_.clear();
    types_.clear();
    module_ = nullptr;
    if (library_) FreeLibrary(static_cast<HMODULE>(library_));
    library_ = nullptr;
    path_.clear();
}

void ScriptModule::Adopt(const RmModule& module) {
    Unload();
    module_ = &module;
    types_ = MakeScriptTypes(module);
}

std::vector<const reflect::TypeDesc*> ScriptModule::Types() const {
    std::vector<const reflect::TypeDesc*> out;
    for (const auto& t : types_) out.push_back(&t->desc);
    for (const Builtin& b : builtins_) {
        for (const auto& t : b.types) {
            if (!Find(t->desc.name) || Find(t->desc.name) == t.get()) out.push_back(&t->desc);  // (DLL に同じ名前があればそちら)
        }
    }
    return out;
}

const ScriptType* ScriptModule::Find(std::string_view name) const {
    for (const auto& t : types_) {
        if (name == t->desc.name) return t.get();
    }
    for (const Builtin& b : builtins_) {
        for (const auto& t : b.types) {
            if (name == t->desc.name) return t.get();
        }
    }
    return nullptr;
}

std::vector<std::string> ScriptModule::SetBuiltins(std::span<const BuiltinScripts> builtins, const RmApi& api) {
    builtins_.clear();
    std::vector<std::string> problems;
    for (const BuiltinScripts& b : builtins) {
        if (!b.info || !b.info->module) continue;
        const RmModule* m = b.info->module(&api);
        if (std::string problem = CheckModule(m); !problem.empty()) {
            problems.push_back(std::format("プラグイン {} のテンプレートのスクリプト: {}", b.plugin.Text(), problem));
            continue;
        }
        builtins_.push_back({b, MakeScriptTypes(*m)});
    }
    return problems;
}

const BuiltinScripts* ScriptModule::BuiltinOf(std::string_view type) const {
    for (const Builtin& b : builtins_) {
        for (const auto& t : b.types) {
            if (type == t->desc.name) return &b.source;
        }
    }
    return nullptr;
}

int ScriptDllNumber(std::wstring_view f) {
    constexpr std::wstring_view pre = L"Scripts_", ext = L".dll";
    if (f.size() <= pre.size() + ext.size() || f.substr(0, pre.size()) != pre || f.substr(f.size() - ext.size()) != ext) return -1;
    const std::wstring_view digits = f.substr(pre.size(), f.size() - pre.size() - ext.size());
    int n = 0;
    for (const wchar_t c : digits) {
        if (c < L'0' || c > L'9' || n > 100000000) return -1;
        n = n * 10 + (c - L'0');
    }
    return n;
}

std::filesystem::path LatestScriptDll(const std::filesystem::path& folder) {
    std::filesystem::path best;
    int bestN = -1;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const int n = ScriptDllNumber(it->path().filename().native());
        if (n > bestN) {
            bestN = n;
            best = it->path();
        }
    }
    return best;
}

int ScriptOrderOf(std::string_view type, std::span<const ScriptOrderEntry> order) {
    for (const ScriptOrderEntry& e : order) {
        if (e.type == type) return e.order;
    }
    return 0;
}

std::vector<std::string> SortScriptTypes(std::vector<std::string> types, std::span<const ScriptOrderEntry> order) {
    std::sort(types.begin(), types.end(), [&](const std::string& a, const std::string& b) {
        const int oa = ScriptOrderOf(a, order), ob = ScriptOrderOf(b, order);
        return oa != ob ? oa < ob : a < b;
    });
    types.erase(std::unique(types.begin(), types.end()), types.end());
    return types;
}

std::vector<ScriptRunner::Instance> ScriptRunner::Collect(Scene& scene, const ScriptModule& module,
                                                          std::span<const ScriptOrderEntry> order) const {
    std::vector<Instance> out;
    std::vector<std::string> present;
    for (const TreeEntry& t : scene.TreeOrder()) {
        SceneEntity* e = scene.Find(t.entity->data.id);
        for (Component& c : e->components) {
            if (!c.Known()) continue;
            if (const ScriptType* type = module.Find(c.type)) {
                out.push_back({e->data.id, type, c.value.Get(), t.activeInHierarchy});
                present.push_back(c.type);
            }
        }
    }
    const std::vector<std::string> sorted = SortScriptTypes(present, order);
    std::unordered_map<std::string_view, size_t> rank;
    for (size_t i = 0; i < sorted.size(); ++i) rank[sorted[i]] = i;
    std::stable_sort(out.begin(), out.end(), [&](const Instance& a, const Instance& b) {
        const size_t ra = rank[a.type->desc.name], rb = rank[b.type->desc.name];
        return ra != rb ? ra < rb : a.entity < b.entity;  // (同じエンティティ: 付けた順)
    });
    return out;
}

bool ScriptRunner::Call(ScriptWorld& world, const Instance& in, int hook, float dt, int other, const RmEvent* event) {
    const void* script = std::exchange(world.currentScript, in.data);
    const int entity = std::exchange(world.currentEntity, in.entity);
    unsigned long code = 0;
    {
        // プロファイラ: 型ごと (画面の名前で)。
        const profile::Scope one(in.type->desc.label, profile::Category::Inherit);
        code = CallScriptHook(*in.type->script, hook, in.data, static_cast<RmEntityId>(in.entity), dt, static_cast<RmEntityId>(std::max(other, 0)),
                              event);
    }
    world.currentScript = script;
    world.currentEntity = entity;
    if (hook == RM_HOOK_END_PLAY || code != 0) world.ScriptEnded(in.data);  // (コルーチンも、スクリプトが持つ物も一緒に終わる)
    if (code == 0) return true;
    crashed_.insert(in.data);
    if (world.log) {
        const SceneEntity* e = world.scene ? world.scene->Find(in.entity) : nullptr;
        world.log(2, std::format("スクリプト「{}」(エンティティ「{}」) が {} の中で止まりました: {}。このスクリプトだけを止めます",
                                 in.type->desc.label, e ? e->data.name : std::string(), HookName(hook), ScriptFaultText(code)));
    }
    return false;
}

void ScriptRunner::Frame(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order, float dt) {
    RM_PROFILE("スクリプト", profile::Category::Scripts);
    world.scene = &scene;
    world.dt = dt;
    world.ReadInput();
    const std::vector<Instance> list = Collect(scene, module, order);
    std::unordered_set<void*> present;
    for (const Instance& in : list) present.insert(in.data);
    // 前のフレームから無効になった: EndPlay (有効に戻ったら BeginPlay をもう一度)。
    for (const Instance& in : list) {
        if (in.active || !started_.contains(in.data)) continue;
        if (!crashed_.contains(in.data)) Call(world, in, 2, 0);
        started_.erase(in.data);
    }
    // エンティティと一緒に消えた: オブジェクトも消えている (呼ぶものはない)。コルーチンも。
    for (void* p : started_) {
        if (!present.contains(p)) world.ScriptEnded(p);
    }
    std::erase_if(started_, [&](void* p) { return !present.contains(p); });
    std::erase_if(crashed_, [&](void* p) { return !present.contains(p); });
    // 新しいもの (前のフレームが作ったものも) の BeginPlay を先に、そのあと全部の Tick。
    for (const Instance& in : list) {
        if (!in.active || started_.contains(in.data) || crashed_.contains(in.data)) continue;
        started_.insert(in.data);
        Call(world, in, 0, 0);
    }
    // Tick の dt はその物の速さを掛けたもの (ヒットストップ・rm::SetLocalTimeScale。止めた物も Tick は呼ぶ: dt 0)。
    const LocalTimeReader local(scene);
    for (const Instance& in : list) {
        if (!in.active || crashed_.contains(in.data) || !started_.contains(in.data)) continue;
        const float own = local.Any() ? dt * local(in.entity) : dt;
        world.dt = own;
        Call(world, in, 1, own);
    }
    world.dt = dt;
    ApplyAsked(scene, world, module, order);  // 壊した / 外したものを片付ける (EndPlay がコルーチンを止める)
    if (!world.coroutines.empty()) {
        RM_PROFILE("コルーチン", profile::Category::Inherit);
        world.ResumeCoroutines();  // 待ちが終わったコルーチン
    }
    DeliverEvents(scene, world, module, order);
    ApplyAsked(scene, world, module, order);  // フレームの終わり
    world.time += dt;
    world.unscaledTime += world.unscaledDt;
    ++world.frame;
}

void QueueSystemEvents(ScriptWorld& world, std::span<const SystemEvent> events) {
    for (const SystemEvent& s : events) {
        QueuedEvent q;
        q.name = s.name;
        q.number = s.number;
        q.text = s.text;
        q.entity = s.entity;
        q.scope = 1;
        q.target = s.target;
        world.events.push_back(std::move(q));
    }
}

void ScriptRunner::DeliverEvents(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order) {
    if (!module.Loaded()) {
        world.events.clear();
        return;
    }
    for (int round = 0; round < 8 && !world.events.empty(); ++round) {
        const std::vector<QueuedEvent> events = std::exchange(world.events, {});
        const std::vector<Instance> list = Collect(scene, module, order);
        for (const QueuedEvent& q : events) {
            std::unordered_set<int> reach;
            if (q.scope == 2) {
                const int roots[] = {q.target};
                reach = scene.Subtree(roots);
            }
            const RmEvent ev{q.name.c_str(), static_cast<RmEntityId>(q.sender), q.number, q.text.c_str(), static_cast<RmEntityId>(q.entity)};
            for (const Instance& in : list) {
                if (!in.type->script->onEvent || !in.active || !started_.contains(in.data) || crashed_.contains(in.data)) continue;
                if ((q.scope == 1 && in.entity != q.target) || (q.scope == 2 && !reach.contains(in.entity))) continue;
                if (!scene.Find(in.entity)) continue;
                Call(world, in, RM_HOOK_EVENT, 0, 0, &ev);
            }
        }
        ApplyAsked(scene, world, module, order);
    }
    if (!world.events.empty()) {
        world.TellOnce("events:loop", "rm::Events: OnEvent の中で送ったイベントが 8 回続いたので、残りは捨てました (送り合いが止まらないかもしれません)");
        world.events.clear();
    }
}

void ScriptRunner::Deliver(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order,
                           std::span<const HookCall> calls) {
    if (!module.Loaded()) {
        world.events.clear();  // (受け取るスクリプトが無い: サービスが送ったものも溜めない)
        return;
    }
    // フックが無くても、サービスが送ったイベント (ゲーム UI の "UIChanged" …) はここで届ける。
    if (calls.empty() && world.events.empty()) return;
    RM_PROFILE("スクリプト (フック)", profile::Category::Scripts);
    world.scene = &scene;
    const std::vector<Instance> list = Collect(scene, module, order);
    for (const HookCall& h : calls) {
        for (const Instance& in : list) {
            // BeginPlay を呼んだものだけ (EndPlay はまだのもの): フックはこの 2 つの間に入る。
            if (in.entity != h.entity || !in.active || !started_.contains(in.data) || crashed_.contains(in.data)) continue;
            Call(world, in, h.hook, 0, h.other);
        }
    }
    ApplyAsked(scene, world, module, order);
    DeliverEvents(scene, world, module, order);  // (それらのフックが送ったもの)
}

void ScriptRunner::FixedStep(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order, float dt) {
    if (!module.Loaded()) return;
    const std::vector<const reflect::TypeDesc*> types = module.Types();
    const bool any = std::any_of(types.begin(), types.end(), [&](const reflect::TypeDesc* t) {
        const ScriptType* st = t ? module.Find(t->name) : nullptr;
        return st && st->script && st->script->onFixedUpdate;
    });
    if (!any) return;  // (OnFixedUpdate を持つ型が無い: 毎刻みスクリプトを集めない)
    RM_PROFILE("スクリプト (固定の刻み)", profile::Category::Scripts);
    world.scene = &scene;
    const float frameDt = std::exchange(world.dt, dt);
    const LocalTimeReader local(scene);
    for (const Instance& in : Collect(scene, module, order)) {
        if (!in.type->script->onFixedUpdate || !in.active || !started_.contains(in.data) || crashed_.contains(in.data)) continue;
        const float own = local.Any() ? dt * local(in.entity) : dt;
        world.dt = own;
        Call(world, in, RM_HOOK_FIXED_UPDATE, own);
    }
    world.dt = frameDt;
    ApplyAsked(scene, world, module, order);
}

void ScriptRunner::ApplyAsked(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order) {
    for (int round = 0; round < 8 && (!world.destroyAsked.empty() || !world.removeAsked.empty()); ++round) {
        const std::vector<int> destroy = std::exchange(world.destroyAsked, {});
        const std::vector<std::pair<int, const void*>> remove = std::exchange(world.removeAsked, {});
        std::vector<int> roots;
        for (const int id : destroy) {
            if (scene.Find(id) && std::find(roots.begin(), roots.end(), id) == roots.end()) roots.push_back(id);
        }
        std::unordered_set<int> gone = scene.Subtree(roots);
        std::unordered_set<const void*> goneObjects;
        for (const auto& [id, object] : remove) goneObjects.insert(object);
        // 去るスクリプトの EndPlay (始まったスクリプトだけ: BeginPlay と EndPlay は必ず対で)。
        auto endPlay = [&](const std::unordered_set<int>& entities) {
            for (const Instance& in : Collect(scene, module, order)) {
                if (!entities.contains(in.entity) && !goneObjects.contains(in.data)) continue;
                if (started_.contains(in.data) && !crashed_.contains(in.data)) Call(world, in, 2, 0);
                started_.erase(in.data);  // (そのメモリに次の新しいスクリプトが入るかもしれない: このスクリプトとは決して見なさない)
                crashed_.erase(in.data);
            }
        };
        endPlay(gone);
        // EndPlay が、去るエンティティの下に別のエンティティを入れたかもしれない (Entity::SetParent)。
        // それも一緒に去るので、そのスクリプトの EndPlay も呼ぶ (2026-11-19: 前は EndPlay 無しで消えていた)。
        for (int pass = 0; pass < 8; ++pass) {
            std::unordered_set<int> joined;
            for (const int id : scene.Subtree(roots)) {
                if (!gone.contains(id)) joined.insert(id);
            }
            if (joined.empty()) break;
            gone.insert(joined.begin(), joined.end());
            endPlay(joined);
        }
        for (const auto& [id, object] : remove) {
            SceneEntity* e = scene.Find(id);
            if (!e || gone.contains(id)) continue;
            for (const Component& c : e->components) {
                if (c.value.Get() != object) continue;
                scene.RemoveComponent(id, c.type, e->NthOf(c));
                break;
            }
        }
        if (!roots.empty()) scene.Delete(roots);
    }
    if (!world.destroyAsked.empty() || !world.removeAsked.empty()) {
        world.TellOnce("destroy:loop", "Destroy / Remove: EndPlay の中で消す依頼が 8 回続いたので、残りは捨てました (消し合いが止まらないかもしれません)");
    }
    world.destroyAsked.clear();
    world.removeAsked.clear();
}

std::vector<ScriptRunner::RunState> ScriptRunner::Remember(const Scene& scene) const {
    std::vector<RunState> out;
    for (const SceneEntity& e : scene.Entities()) {
        for (const Component& c : e.components) {
            void* data = const_cast<void*>(c.value.Get());
            const bool started = data && started_.contains(data), crashed = data && crashed_.contains(data);
            if (started || crashed) out.push_back({e.data.id, c.type, e.NthOf(c), started, crashed});
        }
    }
    return out;
}

void ScriptRunner::Resume(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order,
                          std::span<const RunState> before) {
    Reset();
    world.scene = &scene;
    for (const RunState& r : before) {
        SceneEntity* e = scene.Find(r.entity);
        Component* c = e ? e->FindComponent(r.type, r.nth) : nullptr;
        if (!c || !c->Known() || !module.Find(r.type)) continue;  // (消えたスクリプト: 欠けたものとして残す)
        if (r.started) started_.insert(c->value.Get());
        if (r.crashed) crashed_.insert(c->value.Get());
    }
    for (const Instance& in : Collect(scene, module, order)) {
        if (started_.contains(in.data) && !crashed_.contains(in.data)) Call(world, in, 3, 0);
    }
}

void ScriptRunner::Stop(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order) {
    world.scene = &scene;
    for (const Instance& in : Collect(scene, module, order)) {
        if (started_.contains(in.data) && !crashed_.contains(in.data)) Call(world, in, 2, 0);
    }
    Reset();
    world.AllScriptsEnded();     // (全部: EndPlay 無しで消えたスクリプトのものも)
    world.events.clear();
    world.destroyAsked.clear();  // (シーンごと消える)
    world.removeAsked.clear();
    // Play したシーンは次に捨てる。部品を足したときや、スクリプトを入れ替えたときに作られるスクリプトの
    // 初期値が、ワールドに問い合わせても、そのシーンを見てはいけない。
    world.scene = nullptr;
}

void ScriptRunner::EndScene(Scene& scene, ScriptWorld& world, const ScriptModule& module, std::span<const ScriptOrderEntry> order,
                            const std::unordered_set<int>& keep) {
    world.scene = &scene;
    for (const Instance& in : Collect(scene, module, order)) {
        if (keep.contains(in.entity)) continue;  // (残す物: 動き続ける)
        if (started_.contains(in.data) && !crashed_.contains(in.data)) Call(world, in, 2, 0);
    }
    // 残す物のスクリプトだけを覚えておく (EndPlay の中で物が動いたかもしれない: 集め直す)。
    std::unordered_set<const void*> stay;
    for (const Instance& in : Collect(scene, module, order)) {
        if (keep.contains(in.entity)) stay.insert(in.data);
    }
    std::erase_if(started_, [&](void* p) { return !stay.contains(p); });
    std::erase_if(crashed_, [&](void* p) { return !stay.contains(p); });
    std::vector<uint64_t> stop;
    for (const CoroutineSlot& c : world.coroutines) {
        if (!c.dead && !stay.contains(c.owner)) stop.push_back(c.id);  // (持ち主の無いものも: 今までどおりシーンと一緒に止まる)
    }
    for (const uint64_t id : stop) world.StopCoroutine(id);
    world.events.clear();
    world.destroyAsked.clear();
    world.removeAsked.clear();
    world.scene = nullptr;
}

bool SceneBusy(const ScriptWorld& world) { return world.sceneAsked >= 0 || world.transition.Active(); }

uint64_t NewRandomSeed() {
    static std::atomic<uint64_t> counter{0};
    const uint64_t now = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t c = ++counter;
    return (now * 0x9E3779B97F4A7C15ull) ^ (c * 0xBF58476D1CE4E5B9ull) ^ (now >> 29);
}

namespace {

uint32_t NewSeed() {
    // 画面割れの割れ方: 毎回違う (同じ演出の中では、描く道はこの数から同じ破片を作る)。
    static std::atomic<uint32_t> counter{0};
    const uint64_t now = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    return static_cast<uint32_t>(now ^ (now >> 32)) ^ (++counter * 0x9E3779B9u);
}

std::string SceneNameAt(const ScriptWorld& world, int index) {
    return index >= 0 && static_cast<size_t>(index) < world.sceneNames.size() ? world.sceneNames[static_cast<size_t>(index)] : std::string();
}

// 裏読みの様子 (ゲームの道が見る物は全部ここを通る): リプレイの記録 / 再生のときは門 (ReplayLoads) を通す。
SceneReady LoadStatus(ScriptWorld& world, size_t index) {
    const SceneReady actual = world.loader->Status(index);
    return world.loadGate ? world.loadGate->Gate(index, actual) : actual;
}

// 頼んだシーンを読み終わったか (ローダーが無い = 同期の load: いつも読み終わっている)。まだ頼んでいなければ頼む。
SceneReady AskedReady(ScriptWorld& world, int asked) {
    if (!world.loader || !world.loader->HasHost()) return SceneReady::Ready;
    SceneReady r = LoadStatus(world, static_cast<size_t>(asked));
    if (r == SceneReady::None) {
        world.loader->Request(static_cast<size_t>(asked));
        r = LoadStatus(world, static_cast<size_t>(asked));
    }
    return r == SceneReady::None ? SceneReady::Failed : r;
}

// 読み終わったシーンを受け取る (部品の型は playing と同じ)。
bool TakeAsked(ScriptWorld& world, int asked, const Scene& playing, Scene& next,
               const std::function<bool(size_t index, Scene& into, std::string* error)>& load, std::string* error) {
    next.SetComponentTypes(playing.ComponentTypes(), playing.MultipleTypes());
    next.SetSettingTypes(playing.SettingTypes());
    if (world.loader && world.loader->HasHost()) return world.loader->Take(static_cast<size_t>(asked), next, error);
    return load && load(static_cast<size_t>(asked), next, error);
}

// 切り替える (1 か所): 前のシーンのスクリプトの EndPlay (残す物は除く)、残す物を次のシーンへ移し、playing を次のシーンに。
void SwitchTo(Scene& playing, ScriptWorld& world, ScriptRunner& runner, const ScriptModule& module, std::span<const ScriptOrderEntry> order,
              Scene&& next, int index) {
    std::vector<int> marked;
    for (const SceneEntity& e : playing.Entities()) {
        if (e.data.keep) marked.push_back(e.data.id);
    }
    const std::unordered_set<int> keep = playing.Subtree(marked);
    if (module.Loaded()) {
        runner.EndScene(playing, world, module, order, keep);  // このシーンのスクリプトの EndPlay (残す物は動き続ける)
    } else {
        runner.Reset();
    }
    const KeptMove moved = MoveKept(playing, next);
    if (moved.lifted > 0) {
        world.TellOnce("keep:lift", std::format("シーンを切り替えても残す物のうち {} 個は、親が残さない物なので、一番上に出して次のシーンへ移しました",
                                                moved.lifted));
    }
    if (!moved.ids.empty() && world.log) world.log(0, std::format("シーンを切り替えても残す物: {} 個を次のシーンへ移しました", moved.ids.size()));
    playing = std::move(next);
    world.sceneIndex = index;
    world.switchedKept = moved.ids;
    // 重ねて読んだシーンも一緒に消える (いつも読むシーンの物は残す物なので移っている)。
    std::erase_if(world.added, [](const ScriptWorld::AddedScene& a) { return !a.always; });
    world.scene = &playing;
    world.ResetCursor();  // (カーソルを放す: 次のシーンのスクリプトが BeginPlay でまた決める)
}

}  // namespace

bool AskScene(ScriptWorld& world, int index, const SceneTransition* how) {
    if (SceneBusy(world)) {
        // 二重に頼めない: 後の頼みは捨てる (演出ごとに 1 回知らせる。カットの同じフレームの 2 つ目もここ)。
        if (!std::exchange(world.transition.told, true) && world.log) {
            world.log(1, std::format("シーンの切り替えの途中なので、「{}」への切り替えは捨てました (rm::Game::Transitioning() で分かります)",
                                     SceneNameAt(world, index)));
        }
        return false;
    }
    const SceneTransition use = how ? Sanitized(*how) : world.defaultTransition ? Sanitized(*world.defaultTransition) : CutTransition();
    BeginTransition(world.transition, use, NewSeed());
    world.sceneAsked = index;
    world.askedHow = use;
    world.loadingFor = -1;
    if (world.loader && world.loader->HasHost() && index >= 0) {
        // 別のシーンへの切り替え: ほかの読みかけ (先に読んでいた物・重ねて読む途中の物) は捨てる。
        world.loader->DropOthers(static_cast<size_t>(index));
        world.addAsked.clear();
        world.loader->Request(static_cast<size_t>(index));
        // のぞく系は読み終わってから始める (前の画面を写すのは読み終わった時)。
        if (LoadStatus(world, static_cast<size_t>(index)) != SceneReady::Ready) WaitBeforeStart(world.transition);
    }
    if (world.transition.Active() && world.log) world.log(0, std::format("シーンの切り替えの演出: {} ({:.2f} 秒)", TransitionName(use.kind), use.seconds));
    return true;
}

SceneSwitch SwitchAskedScene(Scene& playing, ScriptWorld& world, ScriptRunner& runner, const ScriptModule& module,
                             std::span<const ScriptOrderEntry> order, const std::function<bool(size_t index, Scene& into, std::string* error)>& load,
                             std::string* error, const std::function<void()>& beforeSwitch) {
    if (world.loader) world.loader->Pump();  // (裏が読み終えた物から Scene を作る)
    if (world.sceneAsked < 0) ApplyAddedScenes(playing, world);  // 重ねて読んだシーン: 読み終わった物をここで足す
    TransitionRun& run = world.transition;
    const int pending = world.sceneAsked;
    // 読み込み中のシーンで待っていた: 読み終わったら、同じ演出でもう一度幕を閉じる (カットはそのまま切り替える)。
    if (pending >= 0 && world.loadingFor == pending && !run.Active()) {
        if (AskedReady(world, pending) == SceneReady::Waiting) return SceneSwitch::None;
        world.loadingFor = -1;
        BeginTransition(run, world.askedHow, NewSeed());
        if (run.Active()) return SceneSwitch::None;  // (次のフレームから閉じ始める)
    }
    const bool running = run.Active();
    if (running && run.phase == TransitionPhase::Wait) {
        // のぞく系: 読み終わるまで始めない (今のシーンが動き続ける)。読めなかったら演出もしない。
        const SceneReady r = pending >= 0 ? AskedReady(world, pending) : SceneReady::Ready;
        if (r == SceneReady::Waiting) return SceneSwitch::None;
        if (r == SceneReady::Failed) ResetTransition(run);
        StartAfterWait(run);
    }
    // 演出: 実時間で進め、切り替える時 (幕: 真ん中、のぞく: 前の画面を写した次のフレーム) まで頼みを残す。
    const bool stepping = run.Active();
    if (stepping && !StepTransition(run, world.unscaledDt)) return SceneSwitch::None;
    if (world.sceneAsked < 0) {
        world.worldAsked = json::Value();
        world.worldAskedScene = -1;
        if (stepping) TransitionSwitched(run);
        return SceneSwitch::None;
    }
    const int asked = world.sceneAsked;
    // 裏で読み終わるのを待つ: 幕は真ん中で閉じたまま (StepTransition が毎フレーム true を返す)、カットは今のシーンが動き続ける。
    if (AskedReady(world, asked) == SceneReady::Waiting) {
        // 読み込み中のシーン: 幕が閉じても読み終わっていないときだけ (すぐ読めるシーンではちらつかない)。それ自身は同期で読む。
        if (stepping && world.loadingScene >= 0 && world.loadingScene != asked && world.loadingFor < 0 && world.loader) {
            Scene shown;
            shown.SetComponentTypes(playing.ComponentTypes(), playing.MultipleTypes());
            shown.SetSettingTypes(playing.SettingTypes());
            std::string why;
            if (!world.loader->LoadNow(static_cast<size_t>(world.loadingScene), shown, &why)) {
                if (world.log) world.log(2, std::format("読み込み中のシーン「{}」を読めないので、幕を閉じたまま待ちます: {}", SceneNameAt(world, world.loadingScene), why));
                world.loadingScene = -1;  // (この Play / ゲームでは、もう使わない)
                return SceneSwitch::None;
            }
            if (beforeSwitch) beforeSwitch();
            const int base = shown.NextId();
            json::Value baselines = WorldBaselines(shown, world.registry ? WorldSaveParts(*world.registry) : std::vector<const WorldSavePartInfo*>{});
            SwitchTo(playing, world, runner, module, order, std::move(shown), world.loadingScene);
            world.sceneBase = base;
            world.sceneBaselines = std::move(baselines);
            world.loadingFor = asked;  // (頼みは残る: 読み終わったら、もう一度幕を閉じて切り替える)
            TransitionSwitched(run);   // 幕を開ける
            return SceneSwitch::Switched;
        }
        return SceneSwitch::None;
    }
    world.sceneAsked = -1;
    world.loadingFor = -1;
    // rm::Save::ReadWorld が頼んだ世界 (この切り替えの 1 回だけ: 失敗しても次へ持ち越さない)。
    const json::Value savedWorld = std::exchange(world.worldAsked, json::Value());
    const int savedWorldScene = std::exchange(world.worldAskedScene, -1);
    // 先に読む: 読めないシーンのときは、Play 中のシーンをそのまま残す (スクリプトは動き続ける。幕は開ける)。
    Scene next;
    if (!TakeAsked(world, asked, playing, next, load, error)) {
        if (stepping && run.Active()) TransitionSwitched(run);
        return SceneSwitch::Failed;
    }
    const int base = next.NextId();  // (読んだまま: 世界のセーブが作り直す物は、ゲームの中で作った物)
    const std::vector<const WorldSavePartInfo*> parts = world.registry ? WorldSaveParts(*world.registry) : std::vector<const WorldSavePartInfo*>{};
    json::Value baselines = WorldBaselines(next, parts);  // (セーブを当てる前の、読んだままの印)
    if (!savedWorld.IsNull()) {
        if (savedWorldScene == asked) {
            reflect::Warnings warnings;
            const WorldApplied done = ApplyWorld(next, savedWorld, world.prefab, warnings, parts);
            if (world.log) {
                for (const std::string& m : warnings) world.log(1, "世界のセーブ: " + m);
                world.log(0, std::format("セーブした世界を読みました: 値を戻した物 {} 個・作り直した物 {} 個・消した物 {} 個", done.restored, done.made,
                                         done.removed));
            }
        } else if (world.log) {
            world.log(1, "世界のセーブを読む前に、別のシーンへの切り替えを頼まれたので、セーブした世界は読みませんでした");
        }
    }
    if (beforeSwitch) beforeSwitch();
    world.sceneAsked = asked;  // (EndPlay の中の頼みは、切り替えの途中なので捨てる: 切り替えはこの 1 回)
    SwitchTo(playing, world, runner, module, order, std::move(next), asked);
    world.sceneAsked = -1;
    world.worldAsked = json::Value();
    world.worldAskedScene = -1;
    world.sceneBase = base;
    world.sceneBaselines = std::move(baselines);
    if (stepping && run.Active()) TransitionSwitched(run);
    return SceneSwitch::Switched;
}

bool IsKept(const Scene& scene, int id) {
    size_t steps = 0;
    for (const SceneEntity* e = scene.Find(id); e && steps++ <= scene.Entities().size(); e = scene.Find(e->data.parent)) {
        if (e->data.keep) return true;
        if (e->data.parent == 0) break;
    }
    return false;
}

KeptMove MoveKept(Scene& from, Scene& into) {
    KeptMove out;
    std::vector<int> marked;
    for (const SceneEntity& e : from.Entities()) {
        if (e.data.keep) marked.push_back(e.data.id);
    }
    if (marked.empty()) return out;
    std::vector<SceneEntity> list = from.Extract(marked, &out.lifted);
    std::unordered_set<int> ids;
    std::unordered_map<int, int> same;
    for (const SceneEntity& e : list) {
        ids.insert(e.data.id);
        same[e.data.id] = e.data.id;
        out.ids.push_back(e.data.id);
    }
    for (SceneEntity& e : list) e.MapEntityRefs(same, true);  // (前のシーンの残さない物を指す参照: もう無い物なので何も指さない)
    out.remapped = into.MakeRoomFor(ids);  // 新しいシーンのぶつかる物の id を付け替える (残す物の id は変えない)
    into.Adopt(std::move(list));
    return out;
}

std::vector<int> MergeScene(Scene& into, Scene&& added, bool keepAll) {
    added.Renumber(into.NextId());  // (Prefab を出すときと同じ: 足す先とぶつからない新しい id)
    std::vector<int> roots;
    for (const SceneEntity& e : added.Entities()) {
        if (e.data.parent == 0) roots.push_back(e.data.id);
    }
    std::vector<SceneEntity> list = added.Extract(roots);
    std::vector<int> ids;
    ids.reserve(list.size());
    for (SceneEntity& e : list) {
        ids.push_back(e.data.id);
        if (keepAll && e.data.parent == 0) e.data.keep = true;
    }
    into.Adopt(std::move(list));
    return ids;
}

int SceneIndexOf(const ScriptWorld& world, const AssetRef& scene) {
    if (scene.Empty()) return -1;
    for (size_t i = 0; i < world.sceneIds.size(); ++i) {
        if (world.sceneIds[i] == scene.guid) return static_cast<int>(i);
    }
    return -1;
}

bool AddScene(ScriptWorld& world, int index) {
    const std::string name = SceneNameAt(world, index);
    auto refuse = [&](std::string_view why) {
        world.TellOnce(std::format("add:{}:{}", name, why), std::format("Game::AddScene(\"{}\"): {}", name, why));
        return false;
    };
    if (index < 0 || static_cast<size_t>(index) >= world.sceneNames.size()) return false;
    if (!world.loader || !world.loader->HasHost()) return refuse("このエンジンでは重ねて読めません");
    if (index == world.sceneIndex) return refuse("今のシーンそのものは重ねて読めません");
    if (SceneAdded(world, index) || std::find(world.addAsked.begin(), world.addAsked.end(), index) != world.addAsked.end()) {
        return refuse("もう重ねて読んでいます (同じシーンは 2 度足せません)");
    }
    if (SceneBusy(world)) return refuse("シーンの切り替えの途中なので、重ねて読みません");
    world.addAsked.push_back(index);
    world.loader->Request(static_cast<size_t>(index));
    return true;
}

void ApplyAddedScenes(Scene& playing, ScriptWorld& world) {
    if (!world.loader) return;
    for (size_t i = 0; i < world.addAsked.size();) {
        const int index = world.addAsked[i];
        if (LoadStatus(world, static_cast<size_t>(index)) == SceneReady::Waiting) {
            ++i;
            continue;
        }
        world.addAsked.erase(world.addAsked.begin() + static_cast<std::ptrdiff_t>(i));
        Scene next;
        next.SetComponentTypes(playing.ComponentTypes(), playing.MultipleTypes());
        next.SetSettingTypes(playing.SettingTypes());
        std::string why;
        if (!world.loader->Take(static_cast<size_t>(index), next, &why)) {
            if (world.log) world.log(2, std::format("シーン「{}」を重ねて読めません: {}", SceneNameAt(world, index), why.empty() ? std::string("読めませんでした") : why));
            continue;
        }
        ScriptWorld::AddedScene a;
        a.index = index;
        a.ids = MergeScene(playing, std::move(next), false);  // (そのスクリプトは次の Frame で BeginPlay)
        if (world.log) world.log(0, std::format("シーン「{}」を重ねて読みました (エンティティ {} 個)", SceneNameAt(world, index), a.ids.size()));
        world.added.push_back(std::move(a));
    }
}

bool RemoveScene(Scene& playing, ScriptWorld& world, int index) {
    const std::string name = SceneNameAt(world, index);
    if (const auto asked = std::find(world.addAsked.begin(), world.addAsked.end(), index); asked != world.addAsked.end()) {
        world.addAsked.erase(asked);  // (まだ読んでいる途中: 読むのをやめる)
        if (world.loader) world.loader->Drop(static_cast<size_t>(index));
        return true;
    }
    const auto it = std::find_if(world.added.begin(), world.added.end(), [&](const ScriptWorld::AddedScene& a) { return a.index == index; });
    if (it == world.added.end()) {
        world.TellOnce("remove:" + name, std::format("Game::RemoveScene(\"{}\"): そのシーンは重ねて読んでいません", name));
        return false;
    }
    if (it->always) {
        world.TellOnce("remove:" + name, std::format("Game::RemoveScene(\"{}\"): いつも読むシーンは外せません (ゲームの設定)", name));
        return false;
    }
    // 残す印の付いた物は消さない: 消す物の下にあれば一番上に出す。
    std::vector<int> gone;
    for (const int id : it->ids) {
        const SceneEntity* e = playing.Find(id);
        if (!e) continue;
        if (e->data.keep) {
            if (e->data.parent != 0 && !IsKept(playing, e->data.parent)) {
                const int one[] = {id};
                playing.Move(one, 0, Scene::kEnd);
            }
            continue;
        }
        if (!IsKept(playing, id)) gone.push_back(id);
    }
    for (const int root : playing.Roots(gone)) world.destroyAsked.push_back(root);  // (フレームの終わりに EndPlay → 消す)
    world.added.erase(it);
    return true;
}

bool SceneAdded(const ScriptWorld& world, int index) {
    return std::any_of(world.added.begin(), world.added.end(), [&](const ScriptWorld::AddedScene& a) { return a.index == index; });
}

bool StartAlwaysScene(Scene& playing, ScriptWorld& world) {
    const int index = world.alwaysScene;
    if (index < 0 || !world.loader || !world.loader->HasHost()) return false;
    const std::string name = SceneNameAt(world, index);
    if (index == world.sceneIndex) {
        if (world.log) world.log(1, std::format("いつも読むシーン「{}」は今のシーンと同じなので、重ねて読みません", name));
        return false;
    }
    Scene next;
    next.SetComponentTypes(playing.ComponentTypes(), playing.MultipleTypes());
    next.SetSettingTypes(playing.SettingTypes());
    std::string why;
    if (!world.loader->LoadNow(static_cast<size_t>(index), next, &why)) {
        if (world.log) world.log(2, std::format("いつも読むシーン「{}」を読めません: {}", name, why));
        return false;
    }
    ScriptWorld::AddedScene a;
    a.index = index;
    a.always = true;
    a.ids = MergeScene(playing, std::move(next), true);
    if (world.log) world.log(0, std::format("いつも読むシーン「{}」を重ねて読みました (エンティティ {} 個。シーンを切り替えても残ります)", name, a.ids.size()));
    world.added.push_back(std::move(a));
    return true;
}

int LoadingSceneIndex(const ScriptWorld& world) {
    if (!world.loader) return -1;
    if (world.sceneAsked >= 0) {
        const size_t at = static_cast<size_t>(world.sceneAsked);
        const SceneReady r = world.loadGate ? world.loadGate->Peek(at, world.loader->Status(at)) : world.loader->Status(at);
        return r == SceneReady::Waiting ? world.sceneAsked : -1;
    }
    const std::optional<size_t> first = world.loader->FirstWaiting();
    return first ? static_cast<int>(*first) : -1;
}

float SceneLoadProgress(const ScriptWorld& world) {
    if (!world.loader) return 1;
    const int at = world.sceneAsked >= 0 ? world.sceneAsked : LoadingSceneIndex(world);
    return at >= 0 ? world.loader->Progress(static_cast<size_t>(at)) : 1.f;
}

std::vector<int> NotOfScene(const Scene& playing, const ScriptWorld& world) {
    std::vector<int> out = world.destroyAsked;
    for (const SceneEntity& e : playing.Entities()) {
        if (e.data.keep) out.push_back(e.data.id);
    }
    for (const ScriptWorld::AddedScene& a : world.added) out.insert(out.end(), a.ids.begin(), a.ids.end());
    return out;
}

void ResetSceneLoading(ScriptWorld& world) {
    if (world.loader) world.loader->Clear();
    world.added.clear();
    world.addAsked.clear();
    world.switchedKept.clear();
    world.loadingFor = -1;
}

void NoteSceneLoaded(ScriptWorld& world, const Scene& scene) {
    world.sceneBase = scene.NextId();  // (これ以上の id はゲームの中で作った物)
    world.sceneBaselines = WorldBaselines(scene, world.registry ? WorldSaveParts(*world.registry) : std::vector<const WorldSavePartInfo*>{});
}

void ScriptRunner::Reset() {
    started_.clear();
    crashed_.clear();
}

}  // namespace rm::game_production
