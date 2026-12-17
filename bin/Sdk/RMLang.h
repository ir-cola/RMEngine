// RMLang.h - スクリプト用のゲームの言語と文字の表 (プラグイン ゲーム UI が提供する。docs/LANGUAGE_DIALOG.md)。
//
//   #include "RMLang.h"
//   rm::Lang::Current();                      // 今の言語 ("ja")
//   rm::Lang::Set("en");                      // 言語を変える (ゲームの設定の「言語の一覧」にある物だけ)。選んだ言語はゲームを閉じても残る
//   for (const std::string& l : rm::Lang::List()) { … }   // 言語の一覧
//   rm::UI::SetText(label, rm::Lang::Text("title.start"));  // 今の言語の文 (無いキー: キーそのもの)
//   rm::Lang::Format("ui.score", score);      // 文の {0} {1} … に数や文字を入れる
//   rm::Lang::SetKey(label, "title.start");   // その文字 (UI) を文字の表のキーで出す (言語を変えるとすぐ変わる)
//
// 文字の表はパネル「文字の表」で書き、ゲームの設定の「言語」に選ぶ。文字 (UI) の「文字の表のキー」に書けば、スクリプトは要らない。
#pragma once

#include "RM.h"
#include "RMLangAbi.h"

#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace rm {
namespace Lang {
namespace detail {
inline const RmLangApi* Get() {
    static const RmLangApi* api = Part<RmLangApi>(RM_PART_LANG, RM_PART_LANG_VERSION);  // エンジンのもの、ずっと
    return api;
}
template <class F>
std::string Read(F get) {
    char buf[256];
    const uint32_t n = get(buf, static_cast<uint32_t>(sizeof(buf)));
    if (n < sizeof(buf)) return std::string(buf, n);
    std::string all(n + 1, '\0');
    get(all.data(), n + 1);
    all.resize(n);
    return all;
}
inline std::string ToText(std::string_view s) { return std::string(s); }
inline std::string ToText(const char* s) { return s ? std::string(s) : std::string(); }
inline std::string ToText(const std::string& s) { return s; }
template <class T>
std::string ToText(const T& v) {
    if constexpr (std::is_same_v<T, bool>) {
        return v ? "true" : "false";
    } else if constexpr (std::is_floating_point_v<T>) {
        std::string s = std::to_string(v);  // ("1.500000" → "1.5")
        if (s.find('.') != std::string::npos) {
            while (!s.empty() && s.back() == '0') s.pop_back();
            if (!s.empty() && s.back() == '.') s.pop_back();
        }
        return s;
    } else {
        return std::to_string(v);
    }
}
inline std::string FormatList(std::string_view key, const std::vector<std::string>& args) {
    const RmLangApi* l = Get();
    if (!l) return std::string(key);
    const std::string k(key);
    std::vector<const char*> ptrs;
    for (const std::string& a : args) ptrs.push_back(a.c_str());
    return Read([&](char* buf, uint32_t cap) { return l->format(Api()->ctx, k.c_str(), ptrs.data(), static_cast<uint32_t>(ptrs.size()), buf, cap); });
}
}  // namespace detail

inline std::string Current() {
    const RmLangApi* l = detail::Get();
    return l ? detail::Read([&](char* buf, uint32_t cap) { return l->current(Api()->ctx, buf, cap); }) : std::string();
}
inline bool Set(std::string_view language) {
    const RmLangApi* l = detail::Get();
    const std::string s(language);
    return l && l->set(Api()->ctx, s.c_str()) != 0;
}
inline std::vector<std::string> List() {
    std::vector<std::string> out;
    const RmLangApi* l = detail::Get();
    if (!l) return out;
    const uint32_t n = l->count(Api()->ctx);
    for (uint32_t i = 0; i < n; ++i) out.push_back(detail::Read([&](char* buf, uint32_t cap) { return l->at(Api()->ctx, i, buf, cap); }));
    return out;
}
inline std::string Text(std::string_view key) { return detail::FormatList(key, {}); }
template <class... A>
std::string Format(std::string_view key, const A&... args) {
    return detail::FormatList(key, {detail::ToText(args)...});
}
inline bool Has(std::string_view key) {
    const RmLangApi* l = detail::Get();
    const std::string k(key);
    return l && l->has(Api()->ctx, k.c_str()) != 0;
}
inline bool SetKey(Entity e, std::string_view key) {
    const RmLangApi* l = detail::Get();
    const std::string k(key);
    return l && l->setKey(Api()->ctx, e.id, k.c_str()) != 0;
}
}  // namespace Lang
}  // namespace rm
