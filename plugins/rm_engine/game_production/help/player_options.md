# 遊ぶ人の設定 (画面と音量)

遊ぶ人がゲームの中で変えた設定を、次に起動しても残します。書き出したゲームのセーブの所 (`%LOCALAPPDATA%\<exe の名前>\Saves\`) の `options.json` に入ります。

## 変えられる物
- **画面**: 表示のしかた (ウィンドウ・フルスクリーン・枠なしの全画面)・ウィンドウの大きさ・垂直同期・目標 FPS
- **音量**: 全体・BGM・効果音 (プラグイン「アクセシビリティ」の組)
- 遊ぶ人が変えていない値は、ゲームの設定の「画面」と「目標 FPS」のままです

## スクリプトから
`#include "RMOptions.h"` を書きます。変えるとすぐ効き、`Save` を呼ぶと次に起動しても残ります。

- `rm::Options::SetWindowMode(rm::WindowMode::Borderless)` / `GetWindowMode()`
- `rm::Options::Resolutions()`: 今のモニターで選べるウィンドウの大きさの一覧
- `rm::Options::SetResolution(1600, 900)` / `Resolution()`
- `rm::Options::SetVSync(false)`・`rm::Options::SetTargetFps(144)` (垂直同期がオフのときの上限)
- `rm::Options::SetNumber("accessibility", "volumeMusic", 50)`
- `rm::Options::Reset("display")`: 画面だけゲームの既定に戻す

## 知っておくこと
- **エディターの Play では窓は変わりません** (値だけが変わります)。書き出したゲームで確かめます
- ウィンドウの大きさは、ウィンドウで表示しているときだけ効きます。フルスクリーンと枠なしは、どちらもモニターの全体を覆います
- 大きさはゲームの設定の「幅」「高さ」と同じ単位です。Windows の拡大率が 125% の PC では、1280 × 720 の窓は 1600 × 900 ピクセルになります
- 設定の画面の見本: テンプレート「ゲーム UI の見本」のタイトルの「画面と音」。表示を変えた後に 10 秒答えが無ければ、元の表示に戻ります
