# 実績 (プラグイン `rm_engine/achievements`)

ゲームの実績 (「最初のボスを倒した」「敵を 100 体倒した」など) を作る土台。設計の元は [NEXT_DESIGN.md](NEXT_DESIGN.md) 14 章。
Steam に出す可能性があるので、**データと API は今から Steamworks の実績の決まりに合わせる**。Steam へ送るつなぎは、出すと決めたときに作る (今は口だけ)。

## 1. 決めたこと (ユーザー 2026-12-17)

| 項目 | 決定 |
|---|---|
| Steam の時期 | **土台だけ・口を作る**。今は自分の PC に保存する土台を作り、Steam へ送る「つなぐ口」(取った・進んだ・取り消したを外へ知らせる差し込み口) だけ用意する。つなぎ「実績 × Steam」は出すと決めたときに作る。Steamworks の SDK はリポジトリに入れない |
| 実績の種類 | **3 つ全部**: 解除だけ・進み具合つき (整数。目標に届いたら自動で解除)・隠し (取るまで名前と説明を見せない。どちらにも付けられる印) |
| 知らせ | **隅に札・位置を選べる**: 絵・「実績を解除」・名前の札がすべって出て約 4 秒で消える。位置 (四隅・上の真ん中)・出す / 出さないは一覧のファイルの設定。既定は右下。続けて取ったら並んで待つ。外のつなぎ (Steam) が自分の知らせを出すときは、自分の札を出さない (設定でオフにできる) |
| エディターでの作り方 | **パネル「実績」で 1 つの一覧**: プロジェクトに 1 つのファイル (`Assets/Achievements.rmachievements`)。行を上から並べ、選んだ行の欄を書く。Undo あり。今の状態 (取った・進み具合) と「取り消す」ボタン |
| スクリプトの API | **文字の ID・Steam に寄せる**: `rm::Achievements::Unlock("first_boss")` など (4 章)。取ったとき `OnEvent` に `"AchievementUnlocked"`。一覧に無い ID は Play 中にコンソールへ警告し、書き出しの検査でも止める |

## 2. Steam の決まりに合わせる所

Steamworks の実績 (`ISteamUserStats`) の形 (2026-12 に Steamworks の文書で知られている形):

| Steam | RM Engine |
|---|---|
| 実績の **API 名** (`SetAchievement("ACH_WIN_ONE_GAME")`。英数字と `_`、128 文字まで = `k_cchStatNameMax`) | 実績の **ID**。英数字と `_` だけ・1〜128 文字。違えばパネルが赤で知らせ、書き出しを止める |
| 名前・説明は**言語ごと** | 名前・説明は `game_ui::TextInLanguage` の並び (会話・文字の表と同じ型。ゲームの設定の「言語の一覧」) |
| **隠し** (Hidden: 取るまで名前と説明を見せない) | 欄「隠す」 |
| 進み具合は**統計** (整数 `int32` の Stat) に結びつけ、最小と最大を決める。届いたら解除 | 欄「目標」(1 以上で進み具合つき。0 = 解除だけ)。進み具合は 0〜目標の整数。届いたら解除。Steam のつなぎは同じ名前の統計を作る形で書き出せる |
| 絵は **2 枚** (取った / 取っていない)・**256 × 256** の正方形 (JPG / PNG / GIF) | 欄「絵 (取った)」「絵 (まだ)」。まだの絵が空なら、取った絵を灰色にして描く。256 × 256 でないとパネルが注意を出す (止めはしない) |
| `ClearAchievement` (取り消す。テスト用)・`ResetAllStats` | `Clear(id)`・`ClearAll()` とパネルの「取り消す」 |
| 取った時刻を持つ (`GetAchievementAndUnlockTime`) | 保存に取った時刻 (UNIX 秒) を持つ |
| Steam は取ったとき自分の知らせ (オーバーレイ) を出す | 外のつなぎが「自分で知らせを出す」と言うとき、自分の札は出さない (設定「外の知らせがあれば出さない」既定オン) |

## 3. 形

```
plugins/rm_engine/achievements/          前提: ゲーム制作・ゲーム UI (言語ごとの文と今の言語)
  runtime/Achievements.*    純粋: 一覧のファイルの型・ID の決まり・状態 (取った・進み具合) の計算・保存の読み書き (テスト: tests/TestAchievements.cpp)
  runtime/AchievementService.*  Play の間のサービス: 一覧を読み、保存を読み書きし、イベントを送り、知らせを積み、つなぐ口に知らせる
  runtime/ScriptAchievements.*  スクリプトの部品 rm_engine.achievements.achievements 版 1 (sdk/RMAchievements.h・RMAchievementsAbi.h)
  runtime/NoticeDraw.*      知らせの札 (ScreenDrawer。核の ui::Painter で。書き出したゲームの入口 RM_RUNTIME_ENTRY もここ)
  editor/AchievementPanel.* パネル「実績」
  editor/Connector.*        ファイルの種類・パネル・書き出しの検査
  templates/achievements_sample  見本 (tools/check_export.ps1 が書き出して --smoke で解除と保存を確かめる)
```

- **一覧のファイル** `.rmachievements` (自己記述の JSON。知らないキーは書き戻す):
  `{ "kind": "rm_engine.achievements", "format": 1, "notice": { … }, "achievements": [ { "id", "name": [ {lang, text} ], "description": [...], "hidden", "goal", "icon", "iconLocked" } ] }`
- ゲームが使う一覧は **ゲームの設定の「実績の一覧」**(`GameSettings::achievements`、アセットの参照。ミキサー・文字の表と同じ形)。パネルが初めて行を足すとき、ファイルを作ってここに入れる。書き出しはこの参照からファイル (と中の絵) をゲームに入れる
- **保存**: セーブと同じフォルダの `achievements.json` (エディターの Play: `<プロジェクト>/Library/Saves`、書き出したゲーム: `%LOCALAPPDATA%\<exe>\Saves`)。
  `{ "kind": "rm_engine.achievement_state", "format": 1, "unlocked": { "<ID>": <UNIX 秒> }, "progress": { "<ID>": <整数> } }`。
  変わったフレームの終わりに書く (1 フレームに何度取っても 1 回)。一覧から消えた ID の記録も捨てずに書き戻す (戻したときに消えないように)
- **つなぐ口** (RuntimeRegistry の点 `rm_engine.achievements.backend`): 項目 `AchievementBackend` = `{ name, unlocked(id), progress(id, now, goal), cleared(id), ownNotice() }`。
  サービスが変わるたびに全部の口に知らせる。Steam のつなぎはここに出す (今は誰も出さない)。始めに「外の記録」と合わせる口は、Steam を作るときに足す

## 4. スクリプトの API (`#include "RMAchievements.h"`)

```cpp
rm::Achievements::Unlock("first_boss");        // 取る (もう取っていれば何もしない)。一覧に無い ID: false (コンソールに警告 1 回)
rm::Achievements::IsUnlocked("first_boss");
rm::Achievements::SetProgress("kill_100", 37); // 進み具合を書く (0〜目標に収める)。目標に届くと取る
rm::Achievements::AddProgress("kill_100");     // 1 足す (数を渡せばその数)
rm::Achievements::GetProgress("kill_100");     // 今の進み具合 (取った解除だけの実績: 1・まだ: 0)
rm::Achievements::Goal("kill_100");            // 目標 (解除だけ: 0)
rm::Achievements::Clear("first_boss");         // 取り消す (テスト用。進み具合も 0 に)
rm::Achievements::ClearAll();
void OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is("AchievementUnlocked")) { … }       // e.text = ID
}
```

- 取ったら、進み具合を下げても取ったまま (Steam と同じ)。取った後の進み具合は目標のまま
- 進み具合を書くたびに保存する (Steam の `StoreStats` は呼ぶ側が決めるが、ここではフレームの終わりにまとめて書く)

## 5. 段階

| 段階 | 版 | 作るもの |
|---|---|---|
| A1 | 0.0.189 | プラグイン「実績」・一覧のファイルの型と ID の決まり・状態の計算・保存の往復・サービス・スクリプトの API・イベント・つなぐ口・ゲームの設定の「実績の一覧」と書き出しに入れる・テスト |
| A2 | 0.0.190 | パネル「実績」: 行の一覧・選んだ行の欄 (Undo)・ファイルを作る・知らせの設定・今の状態と「取り消す」・ID と絵の大きさの注意 |
| A3 | 0.0.191 | 知らせの札 (隅・位置・並んで待つ・外の知らせがあれば出さない)・書き出しの検査 (一覧に無い ID・ID の決まり)・見本・check_export で解除と保存 |
| (後) | — | つなぎ「実績 × Steam」(使う人の PC で Steamworks の SDK を使ってビルド。NEXT_DESIGN 11・15 章と同じ仕組み)・Steamworks の管理画面に入れる形の書き出し |

A1〜A3 は 2026-12-17 に作った (ブランチ `claude/achievements-7dcade`。画面では未確認)。作った所:

- `plugins/rm_engine/achievements/runtime/`: `Achievements.h` (一覧と状態の型・計算・書き出しの検査の ID 探し)・`AchievementService.h` (Play の間: 記録の読み書き・イベント・知らせの列・つなぐ口 `kAchievementBackendPoint`)・`Notice.h` (札の置き場所。純粋)・`NoticeDraw.h` (札を描く)・`sdk/RMAchievements.h` (スクリプト)
- `editor/`: `AchievementPanel` (パネル「実績」)・`Connector` (ファイルの種類・パネル・エディターの Play の札・書き出しの検査と、一覧があればプラグインを入れる)
- 見本 `templates/achievements_sample` (ゲーム ▸ 2D ▸ 実績の見本)。`tools/check_export.ps1` が書き出して 2 回起動する (1 回目に first_clear を取って記録・2 回目に読んで secret_room)
- 外のプラグインに足した所: ゲームの設定の欄 `achievements` (GameSettings.h)・書き出しに一覧を入れる 1 行 (GameExport.cpp の CollectAssets)
- つなぎ「実績 × Steam」は `AchievementBackend` を出すだけで足せる (unlocked / progress / cleared / ownNotice。ownNotice が true なら札は出さない)
