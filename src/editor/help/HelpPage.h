#pragma once
// ヘルプのページの ID をコードに書くときの印 (パネルのタブ・部品の ⋮ の「ヘルプ」)。
//   panel.help = HelpPage("core/editor/panels");
// 中身はそのままの文字だが、RMTests がソースからこの印を探し、どの ID もヘルプのページにあるかを見る
// (リンク切れを、画面で押すまで気づかない、を無くす)。ID はヘルプの木のページの ID ("本 / フォルダー / 名前")。
// 文字の決まり: 英小文字・数字・_・/ だけ (テストが読む形)。

namespace rm::editor {

constexpr const char* HelpPage(const char* id) { return id; }

}  // namespace rm::editor
