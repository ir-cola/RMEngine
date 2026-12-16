#pragma once
// ファイルフォルダの形をしたウィンドウ (ソフトのツールウィンドウ: Windows の枠なし): シートの上にタブ、動かすための帯、その ×。
// ゲーム制作のデバッグ・ゲームの設定と、イラストの書き出しが使う (2026-12-16 ゲーム制作のプラグインから核に移した)。
// レイアウト・形・当たり判定は純粋 (FolderWindow.cpp。テストは TestDebugPanel)。描くのは DrawFolderWindow (Widgets.cpp)。

#include "editor/plugin/Software.h"
#include "ui/Context.h"

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::editor::w {

inline constexpr int kFolderMaxTabs = 8;
inline constexpr float kFolderTabH = 32, kFolderTabGap = 4, kFolderTabRadius = 9, kFolderBodyRadius = 12;
struct FolderWindowLayout {
    ui::Rect tabs[kFolderMaxTabs];
    int tabCount = 0;
    ui::Rect body, close, grip, content;
};
// `tabCount` (1..kFolderMaxTabs) 個のタブのレイアウト。
FolderWindowLayout LayoutFolderWindow(float w, float h, int tabCount);
std::vector<ToolRoundRect> FolderWindowShape(float w, float h, int tabCount);
ToolHit HitFolderWindow(const FolderWindowLayout& l, float x, float y);
// ウィンドウを描く: タブ (`titles` の数だけ。1 つをクリックすると `tab` が変わる)、シート、帯の `status`、
// その × (`close`)。どこに何があるかを返す (選ばれたタブが見せるものは `content` に入る)。
FolderWindowLayout DrawFolderWindow(ui::Context& c, float width, float height, std::span<const std::wstring> titles, int& tab, std::wstring_view status,
                                    const std::function<void()>& close);
// この形の窓の ToolWindowSpec の形と当たり判定 (draw・title・大きさは呼ぶ側が入れる)。
void UseFolderWindowShape(ToolWindowSpec& spec, int tabCount);

}  // namespace rm::editor::w
