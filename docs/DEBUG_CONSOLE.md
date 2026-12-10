# デバッグコンソール (プラグイン `rm_engine/debug_console`)

Play 中と、書き出しで「デバッグコンソールを入れる」をオンにしたゲームの中で開く、コマンドとログの欄。
設計の元は [NEXT_DESIGN.md](NEXT_DESIGN.md) 13-2。版 0.0.136 (2026-12-10) で作った。試し方は [HOW_TO_TRY.md](HOW_TO_TRY.md) 7-85。

## 1. 決めたこと (ユーザー 2026-12-10)

| 項目 | 決定 |
|---|---|
| 開くキー | **`** (日本語のキーボードは **@**: どちらも仮想キー `VK_OEM_3`)。ゲームの設定の「デバッグコンソール ▸ 開くキー」で変えられる |
| 見た目 | **下に入力の行・上にログが積もる** (チャットの形)。閉じている間は、新しい行だけを少しの間 (6 秒・終わりの 1.5 秒で薄く) 下に出す |
| コマンドの書き方 | **英字の名前 + 日本語の別名** (`timescale` = `時間`)。語は空白で分け、空白を含む語は `"…"` |
| 物理の線 | **書き出したゲームでも**出せる (ゲームの描き手 3D / 2D が線を描く) |
| 開いている間 | **ゲームは動いたまま・キーボードはコンソールだけ** (マウス・パッドはゲームへ)。止めたいときは `pause` |
| スクリプトのコマンドの寿命 | **足したスクリプトと一緒に**消える (EndPlay・エンティティと一緒に消える・止まった・■) |
| 置き場 | **別のプラグイン** (前提 = ゲーム制作だけ)。書き出しは設定がオンのときだけゲームに入れる (既定オフ) |
| ログ | **全部を色分け** (情報は白・警告は黄・エラーは赤)。`filter` で絞る |

## 2. 形

```
plugins/rm_engine/debug_console/
  runtime/Console.*         純粋な核: 行・コマンド (名前と別名)・語の分け方・履歴・補う・絞る (テスト: tests/TestDebugConsole.cpp)
  runtime/Commands.*        はじめからあるコマンド (ScriptWorld を変える)
  runtime/ConsoleService.*  Play の間のサービス: キー・打った文字・ログを受ける・線を描かせる・スクリプトのコマンド
  runtime/ConsoleLayout.h   場所の数 (サービスと描き手が同じ物を読む)
  runtime/ConsoleDraw.*     描き手 (ScreenDrawer。核の ui::Painter で。書き出したゲームの入口 RM_RUNTIME_ENTRY もここ)
  runtime/ScriptConsole.*   スクリプトの部品 rm_engine.debug_console.console 版 1 (sdk/RMConsole.h・RMConsoleAbi.h)
  editor/Connector.*        Play 中のゲームビューの上に描く・書き出しの「入れる」(ExportInclude)
  templates/console_sample  見本 (tools/check_export.ps1 が書き出して --smoke で確かめる)
```

ゲーム制作はコンソールを知らない。コンソールのために足した口 (どれも名前にコンソールが無くても使える):

| 口 | 場所 | 役 |
|---|---|---|
| `ScriptWorld::keyboardTaken` | Scripts.h | キーボードをほかの物が使っている: `ArrangeInput` がスクリプトとゲーム UI に渡すキーを離したことにする (`ReleaseKeyboard`)。ゲーム UI は打った文字も受けない |
| `ScriptWorld::hostLines` | Scripts.h | ホストが描く線の置き場 (エディター: rm::Debug と同じ・書き出したゲーム: `GamePlayer` の物を描き手が描く) |
| `ScriptWorld::WatchScriptEnd` | Scripts.h | スクリプトが終わった (`ScriptEnded`)・全部終わる (`AllScriptsEnded`: ■・ゲームの終わり・スクリプトの DLL を外す前) を知らせる |
| `kPlayLinesPoint` / `PlayLinesInfo` | DebugDraw.h | プラグインが出せる線 (物理: 当たりの形。`physics/runtime/ShapeLines.h` をエディターのシーンビューと共有) |
| `kExportIncludePoint` / `ExportInclude` | GameExport.h | 書き出しの設定で入れるプラグイン |
| `GameDrawFrame::debug` | GameDraw.h | 描き手が全部の上に描く線 (書き出したゲーム) |
| `ScreenDrawFrame::services` | GameDraw.h | 画面の上の描き手が、この Play のサービスを読む |
| `InputControl::Backquote` (0xC0)・`GameSettings::debugConsole` | GameSettings.h | 開くキー |

## 3. コマンド

| 名前 | 別名 | すること |
|---|---|---|
| `help [名前]` | ヘルプ | 一覧 / そのコマンドの説明 |
| `clear` | 消す | 行を全部消す |
| `timescale [数]` | 時間 | 時間の倍率を見る / 決める (0〜100: `ClampTimeScale` = rm::SetTimeScale と同じ) |
| `pause` | 一時停止 | 倍率 0 と、前の倍率を切り替える |
| `scene [番号 / 名前]` | シーン | シーンの一覧 (今のものに「(今)」) / 切り替える (`AskScene`: スクリプトの LoadScene と同じ入口) |
| `global [名前 [値]]` | 変数 | グローバル変数の一覧 / 見る / 決める (`ParseGlobalValue`。Vec3 は `global spawn 1, 2, 3`) |
| `lines [名前 on/off]` | 線 | 線の一覧 / 出す・消す。`physics` (当たりの形)・`script` (rm::Debug: 書き出したゲームで。エディターではいつも出ている) |
| `physics.lines [on/off]` | 物理の線 | `lines physics` と同じ (プラグインの線ごとに「<名前>.lines」と「<日本語>の線」ができる) |
| `fps [on/off]` | FPS | 右上に FPS (閉じても出たまま) |
| `filter [all/warn/error] [文字]` | 絞る | ログの行を絞る (打った行と答えはいつも出る)。`filter` だけ: 全部 |

on / off は `on off オン オフ 1 0 true false`。何も書かなければ切り替え。

## 4. キー

| キー | すること |
|---|---|
| 開くキー (`) | 開く・閉じる (押したフレームの文字は捨てる: ` や @ が入力の行に入らない) |
| Enter | 動かす (履歴に残す) |
| Esc | 入力の行を消す。空なら閉じる |
| ← → Home End Backspace Delete (Ctrl で語ごと・Shift で選ぶ)・Ctrl+A / Z / Y | 行の編集 (核の `ui::TextEdit`) |
| ↑ ↓ | 前に打った行 (打っている途中の行は ↓ の最後で戻る) |
| Tab | 最初の語を名前と別名から補う (いくつもあれば候補を出し、共通の所まで) |
| PageUp / PageDown・ホイール | 前の行を見る (右上に ▲ 何行) |

閉じた後、閉じたキー (Esc・`) を離すまではキーをゲームに渡さない (閉じた Esc がゲームのメニューを開かない)。

## 5. スクリプト (`#include "RMConsole.h"`)

```cpp
rm::Console::Add("heal", "回復", "HP を満たす", [this](const rm::Console::Args& args) { hp = maxHp; rm::Console::Print("満たしました"); });
rm::Console::Remove("heal");
rm::Console::Print("1 行");          // PrintWarn・PrintError も。ログ (game.log) には書かない
rm::Console::Run("timescale 0.5");   // 打ったのと同じ (履歴には入れない)
rm::Console::IsOpen();
```

- C の表 (`RmConsoleApi`) は `add(ctx, name, alias, help, run, user, release)`。`user` は DLL が `new` した `std::function`、`release` は DLL の `delete`。
  エンジンはコマンドが消えるとき (足せなかったときも) に `release` を 1 回呼ぶ: 確保と解放が同じ DLL の中で起きる
- 足したときの `ScriptWorld::currentScript` が持ち主。中身を呼ぶ間はそのスクリプトとエンティティを `currentScript` に戻す (その中で始めたコルーチンの持ち主になる)
- 中身はガード付き (`CallScriptCommand`: `__try`)。止まったら、そのコマンドを外し、理由をコンソールとログに出す (壊れたかもしれないデータは放さない)
- コマンドの中から `Run` は 8 段まで (自分を呼ぶ輪で止める)
- **ScriptHeaderInfo は出さない**: `RMConsole.h` を include しただけではゲームに入らない。入れるのは書き出しの設定だけ。入っていないゲームでは部品が無く、どの関数も何もしない (`Add` は false)
- 部品は新しい名前 (`rm_engine.debug_console.console` 版 1)。RM_ABI_VERSION は変えていない

## 6. 書き出し

- 書き出しの窓の「デバッグコンソールを入れる」(`ExportSettings::debugConsole`。プロジェクトの `export` に保存。既定オフ・Undo に積む・Play 中は変えられない)
- オンのとき、`ExportInclude` を出したプラグイン (このプラグイン) を使うプラグインに足す → 生成された main が `rm_runtime__rm_engine__debug_console` を呼ぶ (サービス・部品・描き手)
- オフのとき、コードごと入らない (`tools/check_export.ps1` が テンプレート「ゲーム」の game.log にこのプラグインが無いことを確かめる)
- 書き出したゲームの線: `GamePlayer` が自分の `DebugDraw` を `hostLines` にし、毎フレーム描き手 (`GameDraw3D` / `GameDraw2D`) に渡す

## 7. まだのこと

- タイルマップの当たり (`tilemap_x_physics`) の線はエディターのシーンビューだけ (ゲームの中の `physics` の線には入らない)
- コピー・貼り付け (Ctrl+C / V) は無い (ゲームの中のクリップボードの口が無い)
- コマンドの答えは日本語だけ (書き出したゲームに翻訳の表が無い。ログと同じ)
- 開いたフレームだけは、ゲーム UI の入力欄に開くキーの文字が入ることがある (そのフレームはまだキーボードを取っていない)
- 色はゲームの中なのでエディターのテーマを使わない (`ConsoleDraw.cpp` の `Look` の 1 か所)。画面の部品も `w::` ではなく核の `ui::Painter`
