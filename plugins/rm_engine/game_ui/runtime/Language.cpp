#include "rm_engine/game_ui/runtime/Language.h"

#include "base/Utf.h"
#include "platform/Shell.h"
#include "platform/SystemInfo.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"

#include <format>

namespace rm::game_ui {

json::Value LanguageSaveToJson(std::string_view language) {
    json::Value doc = json::Value::MakeObject();
    doc.Set("kind", json::Value(std::string(kLanguageSaveKind)));
    doc.Set("format", json::Value(int64_t{1}));
    doc.Set("language", json::Value(std::string(language)));
    return doc;
}

std::string LanguageFromJson(const json::Value& doc) {
    if (!doc.IsObject() || doc.Get("kind").AsString() != kLanguageSaveKind) return {};
    return doc.Get("language").AsString();
}

void LoadTextBook(TextBook& book, const game_production::LanguageSettings& settings, const AssetBytes& asset,
                  const std::function<void(int level, std::string_view text)>& log) {
    book.Clear();
    book.SetFallback(settings.list);
    if (!asset) return;
    for (const AssetRef& ref : settings.tables) {
        if (ref.Empty()) continue;
        const auto bytes = asset(ref);
        if (!bytes) {
            if (log) log(1, std::format("文字の表が見つかりません ({})", ref.guid));
            continue;
        }
        std::string err;
        if (auto t = ReadTextTable(*bytes, &err)) {
            book.Add(*t);
        } else if (log) {
            log(1, std::format("文字の表を読めません ({}): {}", ref.guid, err));
        }
    }
}

size_t TextBookStamp(const game_production::LanguageSettings& settings, const AssetBytes& asset) {
    size_t h = std::hash<size_t>{}(settings.tables.size());
    auto mix = [&h](size_t v) { h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); };
    for (const std::string& l : settings.list) mix(std::hash<std::string>{}(l));
    for (const AssetRef& ref : settings.tables) {
        mix(std::hash<std::string>{}(ref.guid));
        if (asset && !ref.Empty()) {
            if (const auto bytes = asset(ref)) mix(std::hash<std::string>{}(*bytes));
        }
    }
    return h;
}

const std::string& ShownText(const UiText& t, const TextBook* book, std::string_view lang) {
    if (book && !t.key.empty()) {
        if (const std::string* s = book->Find(t.key, lang)) return *s;
    }
    return t.text;
}

const std::string& ShownPlaceholder(const UiInputField& f, const TextBook* book, std::string_view lang) {
    if (book && !f.placeholderKey.empty()) {
        if (const std::string* s = book->Find(f.placeholderKey, lang)) return *s;
    }
    return f.placeholder;
}

void GameLanguage::Start(const game_production::LanguageSettings& settings, const AssetBytes& asset, std::string_view saved, std::string_view os,
                         const std::function<void(int level, std::string_view text)>& log) {
    list_ = settings.list;
    LoadTextBook(book_, settings, asset, log);
    current_ = PickLanguage(list_, saved, settings.start, os);
    started_ = true;
}

bool GameLanguage::Set(std::string_view language) {
    for (const std::string& l : list_) {
        if (SameLanguage(l, language)) {
            current_ = l;
            return true;
        }
    }
    return false;
}

std::string ReadSavedLanguage(const std::filesystem::path& saveFolder) {
    if (saveFolder.empty()) return {};
    const std::filesystem::path file = saveFolder / kLanguageFileName;
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return {};
    std::string err;
    const auto bytes = platform::ReadFileBytes(file, &err);
    if (!bytes) return {};
    const auto doc = json::Parse(*bytes);
    return doc ? LanguageFromJson(*doc) : std::string();
}

bool WriteSavedLanguage(const std::filesystem::path& saveFolder, std::string_view language, std::string* why) {
    if (saveFolder.empty()) return true;
    std::error_code ec;
    std::filesystem::create_directories(saveFolder, ec);
    return platform::WriteFileAtomic(saveFolder / kLanguageFileName, json::Write(LanguageSaveToJson(language)), why);
}

const std::string& OsLanguage() {
    static const std::string os = platform::UserLanguage();
    return os;
}

void LanguageView::Refresh(const game_production::LanguageSettings& settings, const AssetBytes& asset, bool playing) {
    if (playing) {
        if (const GameLanguage* g = PlayingLanguage(); g && g->Started()) {
            book_ = &g->Book();
            current_ = g->Current();
            return;
        }
    }
    const size_t stamp = TextBookStamp(settings, asset);
    if (!loaded_ || stamp != stamp_) {
        LoadTextBook(own_, settings, asset);
        stamp_ = stamp;
        loaded_ = true;
    }
    book_ = &own_;
    current_ = PickLanguage(settings.list, {}, settings.start, OsLanguage());
}

namespace {
const GameLanguage*& Playing() {
    static const GameLanguage* now = nullptr;
    return now;
}
}  // namespace

const GameLanguage* PlayingLanguage() { return Playing(); }
void SetPlayingLanguage(const GameLanguage* language) { Playing() = language; }

}  // namespace rm::game_ui
