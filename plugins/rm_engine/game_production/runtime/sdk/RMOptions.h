// RMOptions.h - スクリプト用の遊ぶ人の設定 (セーブの所の options.json。docs/ACCESSIBILITY.md 2-a)。
//
//   #include "RMOptions.h"
//   float shake = rm::Options::Number("accessibility", "shake");   // 画面の揺れ (%)
//   rm::Options::SetNumber("accessibility", "shake", 50);          // 変える (すぐ効く。値が変わると OnEvent("OptionsChanged"))
//   rm::Options::SetBool("accessibility", "reduceMotion", true);
//   rm::Options::Save();                                           // options.json に書く (ゲームを閉じても残る)
//   rm::Options::Reset("accessibility");                           // ゲームの既定に戻す ("" で全部)
//
//   画面 (書き出したゲームで効く。エディターの Play では窓は変わらない。ウィンドウの大きさは、ウィンドウで表示しているときだけ):
//   rm::Options::SetWindowMode(rm::WindowMode::Borderless);        // 次に描くときに変わる
//   for (rm::ScreenSize s : rm::Options::Resolutions()) …          // このモニターで選べる大きさ
//   rm::Options::SetResolution(1600, 900);
//   rm::Options::SetVSync(false);  rm::Options::SetTargetFps(144);
//   rm::Options::SetRenderScale(75);                               // 3D の絵を画面の 75% の細かさで描く (軽くなり、ぼやける)
//   Alt+Enter は全画面とウィンドウを切り替え、表示のしかたを options.json に残す (スクリプトは要らない)。
//
// 組はプラグインが出す: "display" (画面: ゲーム制作)、"accessibility" (プラグイン「アクセシビリティ」: 欄の名前はヘルプか
// Accessibility.h。音量 volumeMaster / volumeMusic / volumeEffects もここ)、"graphics" (3D の画質)。
// 入っていない組・無い欄は既定の値 (def) を返し、Set は何もしない。
#pragma once

#include "RM.h"
#include "RMOptionsAbi.h"

#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace rm {
// 表示のしかた。Fullscreen と Borderless は、どちらもモニターの全体を枠なしの窓で覆う。
enum class WindowMode { Windowed, Fullscreen, Borderless };
struct ScreenSize {
    int width = 0, height = 0;
    bool operator==(const ScreenSize& o) const { return width == o.width && height == o.height; }
    bool operator!=(const ScreenSize& o) const { return !(*this == o); }
};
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

// --- 画面 ("display" の組) ---
inline WindowMode GetWindowMode() {
    const std::string s = Text("display", "mode");
    return s == "Fullscreen" ? WindowMode::Fullscreen : s == "Borderless" ? WindowMode::Borderless : WindowMode::Windowed;
}
inline bool SetWindowMode(WindowMode mode) {
    return SetText("display", "mode", mode == WindowMode::Fullscreen ? "Fullscreen" : mode == WindowMode::Borderless ? "Borderless" : "Windowed");
}
// ウィンドウで表示しているときの大きさ。
inline ScreenSize Resolution() { return {static_cast<int>(Number("display", "width")), static_cast<int>(Number("display", "height"))}; }
inline bool SetResolution(int width, int height) { return SetNumber("display", "width", width) && SetNumber("display", "height", height); }
inline std::vector<ScreenSize> Resolutions() {
    const RmOptionsApi* o = detail::Get();
    if (!o) return {};
    int32_t w[64], h[64];
    const uint32_t n = o->screenSizes(Api()->ctx, w, h, 64);
    std::vector<ScreenSize> out;
    for (uint32_t i = 0; i < n && i < 64; ++i) out.push_back({w[i], h[i]});
    return out;
}
inline bool VSync() { return Bool("display", "vsync", true); }
inline bool SetVSync(bool on) { return SetBool("display", "vsync", on); }
// 垂直同期がオフのときの、1 秒のコマ数の上限 (1〜240)。
inline int TargetFps() { return static_cast<int>(Number("display", "targetFps", 60)); }
inline bool SetTargetFps(int fps) { return SetNumber("display", "targetFps", fps); }
// 描く細かさ (%。50〜100): 3D の絵を画面の縦横の何 % で描いて引き伸ばすか (ゲーム UI と 2D はそのまま)。-1: 3D のゲームではない。
inline int RenderScale() { return static_cast<int>(Number("graphics", "renderScale", -1)); }
inline bool SetRenderScale(int percent) { return SetNumber("graphics", "renderScale", percent); }
}  // namespace Options
}  // namespace rm
