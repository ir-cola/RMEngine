#pragma once
// デバッグコンソールの場所と見た目の数 (ゲームの画面の DIP)。サービス (IME の窓の場所・PageUp の行数) と描き手 (ConsoleDraw) が
// 同じ物を読む (式は 1 か所)。開いている間: 下に入力の行、その上にログが積もる。閉じている間: 新しい行だけを少しの間、下に。

#include "base/Math.h"
#include "ui/Types.h"

#include <algorithm>
#include <cstddef>

namespace rm::debug_console {

inline constexpr float kTextSize = 14.f;
inline constexpr float kLineHeight = 18.f;
inline constexpr float kMargin = 8.f;
inline constexpr float kInputHeight = 26.f;
inline constexpr float kPanelShare = 0.45f;     // 開いたときの高さ (画面の高さのうち)
inline constexpr size_t kClosedRows = 6;        // 閉じているときに見せる行の数
inline constexpr double kClosedSeconds = 6.0;   // ... 足してから何秒見せるか
inline constexpr double kFadeSeconds = 1.5;     // ... そのうち終わりの何秒で薄くなるか

struct ConsoleLayout {
    ui::Rect panel;  // 開いたときの背景
    ui::Rect log;    // ログの行 (下から積む)
    ui::Rect input;  // 入力の行
    size_t rows = 1; // ログの行がいくつ入るか
};

inline ConsoleLayout LayoutFor(Vec2 screen) {
    ConsoleLayout l;
    const float panelH = std::min(screen.y, std::max(screen.y * kPanelShare, kInputHeight + kLineHeight * 3 + kMargin * 3));
    l.panel = {0, screen.y - panelH, screen.x, panelH};
    l.input = {kMargin, screen.y - kMargin - kInputHeight, std::max(0.f, screen.x - 2 * kMargin), kInputHeight};
    const float top = l.panel.y + kMargin;
    l.log = {kMargin + 6, top, std::max(0.f, screen.x - 2 * kMargin - 12), std::max(0.f, l.input.y - 4 - top)};
    l.rows = std::max<size_t>(1, static_cast<size_t>(l.log.h / kLineHeight));
    return l;
}

}  // namespace rm::debug_console
