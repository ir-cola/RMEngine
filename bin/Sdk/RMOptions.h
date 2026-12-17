// RMOptions.h - スクリプト用の遊ぶ人の設定 (セーブの所の options.json。docs/ACCESSIBILITY.md 2-a)。
//
//   #include "RMOptions.h"
//   float shake = rm::Options::Number("accessibility", "shake");   // 画面の揺れ (%)
//   rm::Options::SetNumber("accessibility", "shake", 50);          // 変える (すぐ効く。値が変わると OnEvent("OptionsChanged"))
//   rm::Options::SetBool("accessibility", "reduceMotion", true);
//   rm::Options::Save();                                           // options.json に書く (ゲームを閉じても残る)
//   rm::Options::Reset("accessibility");                           // ゲームの既定に戻す ("" で全部)
//
// 組はプラグインが出す: "accessibility" (プラグイン「アクセシビリティ」: 欄の名前はヘルプか Accessibility.h)、"quality" (3D の画質)。
// 入っていない組・無い欄は既定の値 (def) を返し、Set は何もしない。
#pragma once

#include "RM.h"
#include "RMOptionsAbi.h"

#include <cstdlib>
#include <string>
#include <string_view>

namespace rm {
namespace Options {
namespace detail {
inline const RmOptionsApi* Get() {
    static const RmOptionsApi* api = Part<RmOptionsApi>(RM_PART_OPTIONS, RM_PART_OPTIONS_VERSION);  // エンジンのもの、ずっと
    return api;
}
// その欄の JSON の文字 ("": 無い)。
inline std::string Raw(std::string_view group, std::string_view field) {
    const RmOptionsApi* o = Get();
    if (!o) return {};
    const std::string g(group), f(field);
    char buf[128];
    const uint32_t n = o->get(Api()->ctx, g.c_str(), f.c_str(), buf, static_cast<uint32_t>(sizeof(buf)));
    if (n < sizeof(buf)) return std::string(buf, n);
    std::string all(n + 1, '\0');
    o->get(Api()->ctx, g.c_str(), f.c_str(), all.data(), n + 1);
    all.resize(n);
    return all;
}
inline bool SetRaw(std::string_view group, std::string_view field, const std::string& json) {
    const RmOptionsApi* o = Get();
    const std::string g(group), f(field);
    return o && o->set(Api()->ctx, g.c_str(), f.c_str(), json.c_str()) != 0;
}
}  // namespace detail

inline double Number(std::string_view group, std::string_view field, double def = 0) {
    const std::string s = detail::Raw(group, field);
    if (s.empty() || s == "true" || s == "false" || s[0] == '"') return def;
    return std::strtod(s.c_str(), nullptr);
}
inline bool Bool(std::string_view group, std::string_view field, bool def = false) {
    const std::string s = detail::Raw(group, field);
    return s == "true" ? true : s == "false" ? false : def;
}
inline bool SetNumber(std::string_view group, std::string_view field, double value) { return detail::SetRaw(group, field, std::to_string(value)); }
inline bool SetBool(std::string_view group, std::string_view field, bool value) { return detail::SetRaw(group, field, value ? "true" : "false"); }
// 列挙の欄は名前の文字で ("Protan")。
inline std::string Text(std::string_view group, std::string_view field, std::string_view def = {}) {
    const std::string s = detail::Raw(group, field);
    if (s.size() < 2 || s.front() != '"' || s.back() != '"') return std::string(def);
    return s.substr(1, s.size() - 2);  // (名前に " や \ は入らない)
}
inline bool SetText(std::string_view group, std::string_view field, std::string_view value) {
    std::string json = "\"";
    for (char c : value) {
        if (c == '"' || c == '\\') json += '\\';
        json += c;
    }
    json += '"';
    return detail::SetRaw(group, field, json);
}
inline bool Save() {
    const RmOptionsApi* o = detail::Get();
    return o && o->save(Api()->ctx) != 0;
}
inline bool Reset(std::string_view group = {}) {
    const RmOptionsApi* o = detail::Get();
    const std::string g(group);
    return o && o->reset(Api()->ctx, g.c_str()) != 0;
}
}  // namespace Options
}  // namespace rm
