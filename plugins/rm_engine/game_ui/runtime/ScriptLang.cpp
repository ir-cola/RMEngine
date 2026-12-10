// スクリプトの API (RMLang.h / RMLangAbi.h): ゲームの言語と文字の表。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_ui/runtime/ScriptLang.h"

#include "rm_engine/game_ui/runtime/TextTable.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiService.h"
#include "rm_engine/game_ui/runtime/sdk/RMLangAbi.h"

#include <cstring>
#include <format>
#include <limits>

namespace rm::game_ui {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

UiService* Service(void* ctx) {
    ScriptWorld& w = World(ctx);
    return w.services ? dynamic_cast<UiService*>(w.services->Find(kUiServiceName)) : nullptr;
}
// 今のゲームの言語 (UI のサービスが無い (テスト・UI の無いゲーム): null)。
GameLanguage* LanguageOf(void* ctx) {
    UiService* ui = Service(ctx);
    return ui ? &ui->Language(&World(ctx)) : nullptr;
}

uint32_t Copy(const std::string& s, char* buf, uint32_t cap) {
    if (buf && cap > 0) {
        const size_t n = std::min<size_t>(s.size(), cap - 1);
        std::memcpy(buf, s.data(), n);
        buf[n] = 0;
    }
    return static_cast<uint32_t>(s.size());
}

uint32_t Current(void* ctx, char* buf, uint32_t cap) {
    const GameLanguage* l = LanguageOf(ctx);
    return Copy(l ? l->Current() : std::string(), buf, cap);
}

int Set(void* ctx, const char* language) {
    UiService* ui = Service(ctx);
    if (!ui || !language) return 0;
    if (ui->SetLanguage(language, &World(ctx))) return 1;
    World(ctx).TellOnce(std::string("lang:") + language,
                        std::format("rm::Lang::Set: 「{}」はゲームの設定の「言語の一覧」にありません", language));
    return 0;
}

uint32_t Count(void* ctx) {
    const GameLanguage* l = LanguageOf(ctx);
    return l ? static_cast<uint32_t>(l->List().size()) : 0;
}

uint32_t At(void* ctx, uint32_t index, char* buf, uint32_t cap) {
    const GameLanguage* l = LanguageOf(ctx);
    return Copy(l && index < l->List().size() ? l->List()[index] : std::string(), buf, cap);
}

uint32_t Format(void* ctx, const char* key, const char* const* args, uint32_t n, char* buf, uint32_t cap) {
    const std::string k = key ? key : "";
    const GameLanguage* l = LanguageOf(ctx);
    const std::string* text = l ? l->Find(k) : nullptr;
    if (!text) {
        if (!k.empty()) World(ctx).TellOnce("lang-key:" + k, std::format("rm::Lang: 文字の表にキー「{}」がありません (今の言語の文が無いときも)", k));
        return Copy(k, buf, cap);
    }
    std::vector<std::string> list;
    for (uint32_t i = 0; args && i < n && i < 100; ++i) list.emplace_back(args[i] ? args[i] : "");
    return Copy(n == 0 ? *text : FormatText(*text, list), buf, cap);
}

int Has(void* ctx, const char* key) {
    const GameLanguage* l = LanguageOf(ctx);
    return l && key && l->Book().Has(key) ? 1 : 0;
}

int SetKey(void* ctx, uint64_t id, const char* key) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || id == 0 || id > static_cast<uint64_t>(std::numeric_limits<int>::max())) return 0;
    game_production::SceneEntity* e = w.scene->Find(static_cast<int>(id));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<UiText>().name) : nullptr;
    if (!c || !c->Known()) return 0;
    static_cast<UiText*>(c->value.Get())->key = key ? key : "";
    return 1;
}

constexpr RmLangApi kTable{&Current, &Set, &Count, &At, &Format, &Has, &SetKey};

}  // namespace

const game_production::ScriptApiPart& ScriptLangPart() {
    static const game_production::ScriptApiPart part{RM_PART_LANG, RM_PART_LANG_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_ui
