# 物の Tween (時間をかけて動かす・回す・大きくする・色を変える)

2026-12-07。ROADMAP 作る順 3。今の Tween は UI の要素の `rm::UI::MoveTo / ScaleTo / RotateTo / FadeTo` だけ (`game_ui`)。
前のエンジン (TestEngine 作業内容 #31) も UI だけだった。これを全部の物 (3D・2D) に広げる。

## 1. 決めたこと (ユーザー、2026-12-07)

| 問い | 決まり |
|---|---|
| スクリプトの書き方 | **`rm::Tween::` で 3D と 2D に共通** (`rm::Tween::MoveTo(e, {x, y, z}, 0.5f)`)。中で、その物が 3D なら 3D、2D なら 2D の Transform を動かす。UI の `rm::UI::MoveTo` などはそのまま残す |
| 最初に入れる物 | MoveTo / RotateTo / ScaleTo と速さの曲線 (必ず) + **待つ・繰り返す・往復** + **終わったら知らせる** (OnEvent に `TweenDone`) + **今からの差** (MoveBy など) + **色と透明度** (ColorTo / FadeTo) — 全部 |
| スクリプトを書かない部品 | **作る**: 部品「動き (Tween)」(浮き沈み・回り続ける・往復を欄で) |
| 剛体を動かすとき | **その間だけ物理を止める** (キネマティック: ほかを押すが重力では落ちない)。終わったら元に戻る。動く床にも使える |

## 2. 形 (推し。プラグインの並び)

```
src/base/Ease.h                      速さの曲線 (純粋)。今の game_ui の Ease (UiMotion.cpp) をここへ移し、UI もこれを使う (憲法 2)
plugins/rm_engine/tween/             Tween の核 (ゲーム制作の上)
  runtime/TweenMath.h/.cpp           純粋: 1 つの Tween の進み (待つ・繰り返す・往復・差・終わり)。テストはここ
  runtime/TweenWorld.h/.cpp          エンティティ × つまみ (位置・回転・大きさ・色) ごとの今の Tween。システム「Tween」が毎フレーム進める
  runtime/Motion.h                   部品「動き (Tween)」(RM_STRUCT)
  runtime/sdk/RMTween.h              スクリプトの rm::Tween:: (部分 tween、版 1)
  runtime/TweenTarget.h              口: 「つまみ」を読む・書く物 (rm_engine.tween.target) と、位置・回転を動かす間を知らせる先
                                     (rm_engine.tween.mover: allow / begin / end)。下のつなぎが差し出す
  runtime/ScriptTween.h/.cpp         スクリプトの部分 rm_engine.tween.tween (版 1) の表
plugins/rm_engine/tween_x_3d/        つなぎ Tween × 3D: Transform (3D) の位置・回転・大きさ、メッシュの「色」(MeshRenderer::color。色・透明度)
  templates/tween_3d/                見本のテンプレート「物の Tween の見本 (3D)」(スクリプトなし。check_export が書き出して動かす)
plugins/rm_engine/tween_x_2d/        つなぎ Tween × 2D: Transform 2D、スプライトの色
plugins/rm_engine/tween_x_physics/   つなぎ Tween × 物理: Tween の間だけ剛体をキネマティックに (終わったら戻す)。キャラクターは断る
```

- **書き出し**: 部品を使わずスクリプトだけで `rm::Tween` を使うゲームにも Tween が入るように、ゲーム制作に口
  `rm_engine.game_production.script_header` (ScriptHeaderInfo: そのプラグインの SDK のヘッダーの名前) を足した。書き出すときに
  Assets/Scripts のファイルの `#include "…"` を読み、そのヘッダーを出すプラグインを入れる (Tween は `RMTween.h`)。
  ほかの SDK (RMPhysics.h など) はまだこの口を使っていない (部品から入るので今は困らない)

- **核はどの空間も知らない**。Tween が動かす値は「つまみ」(位置 Vec3・回転・大きさ・色 Color) で、読む・書くのは口 `TweenTarget` に寄せられたつなぎ。
  3D と 2D の両方を持つ物は無い (同じエンティティに Transform と Transform 2D は付かない) ので、答えたつなぎが 1 つ使われる
- 2D の位置は z = 0 の Vec3、2D の回転は Z のまわりの度。大きさは 2D では x・y だけ使う
- **回転**: RotateTo は Transform の回転 (度・オイラー角) をそのまま混ぜる (UI と同じ、分かりやすい。360 を超えて回せる)。
  向きの最短 (四元数) は後で要れば `RotateToward` として足す

## 3. スクリプト (RMTween.h)

```cpp
#include "RMTween.h"
rm::Tween::MoveTo(door, {0, 3, 0}, 1.0f);                         // そこへ 1 秒 (既定の曲線は Out)
rm::Tween::MoveBy(coin, {0, 0.3f, 0}, 0.8f, rm::Tween::Ease::InOut,
                  {.loop = rm::Tween::Loop::PingPong});           // 今から +0.3 m を往復し続ける
rm::Tween::RotateBy(fan, {0, 360, 0}, 2.0f, rm::Tween::Ease::Linear, {.loop = rm::Tween::Loop::Repeat});
rm::Tween::ScaleTo(pop, {1.2f, 1.2f, 1.2f}, 0.2f, rm::Tween::Ease::Back, {.delay = 0.5f});
rm::Tween::FadeTo(ghost, 0.f, 1.0f);                              // 透明度だけ
rm::Tween::ColorTo(lamp, {1, 0.3f, 0.3f, 1}, 0.5f);
rm::Tween::Stop(door);                                            // 全部止める (その場で止まる)
bool moving = rm::Tween::Playing(door);
// 終わったら: その物のスクリプトの OnEvent に e.name == "TweenDone" (e.text: "move" / "rotate" / "scale" / "color"。e.number: 頼んだときの番号)
```

- オプション `{.delay, .loop (Once / Repeat / PingPong), .count (繰り返す回数。0: ずっと), .id (TweenDone で返す数)}`
- 同じ物の同じつまみに新しい Tween を頼むと、前のものは**そこで止めて**新しいものに替える (UI と同じ)。ほかのつまみは続く
- 物を消す / Play を止めると Tween も消える。Play の前の値に戻すのは Play の仕組み (止めるとシーンが元に戻る) のまま

## 4. 部品「動き (Tween)」

| 欄 | 中身 |
|---|---|
| 何を | 位置 / 回転 / 大きさ / 色 |
| どう | ここへ (To) / 今から足す (By) |
| 値 | Vec3 (色のときは色の欄) |
| 秒・曲線・待つ | |
| 繰り返し | 1 回 / 繰り返す / 往復 (と回数) |
| 始める | Play で始める (切ると、スクリプトの `rm::Tween::Play(e)` で始める) |

- 1 つの物に何個でも付けてよい (浮き沈み + 回る)。同じつまみの部品が 2 つあれば後のものが勝つ (コンソールに 1 回知らせる)
- 書き方はスクリプトの rm::Tween と同じ計算 (TweenMath) を通る (憲法 3)

## 5. 剛体 (つなぎ Tween × 物理)

- Tween が位置・回転を動かし始めたら、その物の剛体を**キネマティック**にして、Tween が決めた場所へ `MoveKinematic` で運ぶ
  (テレポートではないので、上に乗った物も運ばれ、ぶつかった物は押される)。全部の Tween が終わったら元の種類に戻す
- キャラクター (物理のキャラクター) は Tween で動かさない (コンソールに 1 回知らせる)。キャラクターは簡易移動・スクリプトで

## 6. 段階

1. ✓ `base/Ease.h` に曲線を移す (UI のテストが同じに通る) + TweenMath (純粋とテスト)
2. ✓ tween の核: TweenWorld・システム・口 TweenTarget・RMTween.h・TweenDone
3. ✓ つなぎ × 3D と × 2D (位置・回転・大きさ・色)。書き出したゲームでも動く (check_export に見本 tween_3d)
4. ✓ 部品「動き (Tween)」(インスペクター・Undo は RM_STRUCT から)
5. ✓ つなぎ × 物理 (キネマティック)
6. ✓ HOW_TO_TRY (7-60)・ヘルプ (tween/help・tween_x_physics/help)。updates は版を上げるときに

テストは tests/TestTween.cpp (計算・3D の物が着いて TweenDone・スクリプトの表・部品「動き」・2D・剛体のキネマティックと運ぶ・
書き出しのヘッダーの読み取り)。本物のスクリプトのコンパイラーで RMTween.h を通すのは TestScriptBuild の Waiter。

## 7. 気をつけること

- **3D の透明度 (確かめた・決めた 2026-12-07)**: 描くとき (Renderer3D) は `MeshDraw::color` のアルファが 1 より小さいと、
  マテリアルが不透明でも「透ける物」として後ろから順に混ぜて描く (シェーダーも不透明・切り抜きの材質で color.a をそのまま出す)。
  だから**効く**。ただし色はこれまで描く側の決まった値 (形は灰色・モデルは白) で、物ごとに変えられなかったので、
  メッシュに欄「色」(`MeshRenderer::color`、既定 白) を足し、描く色に掛ける (`Tinted`。書き出したゲーム・ゲームビュー・
  シーンビューで同じ)。決まり:
  - 1: これまでと同じ (不透明の材質は不透明で描く)
  - 0 と 1 の間: 透けて描く。**影は落とす** (影の深さは不透明として描く。半分の影にはしない)。周りの暗さ (AO) には入らない
  - 0: **描かない** (影も落とさない)。FadeTo(0) で消えた物の影だけ残らないように
  - ナビメッシュの指紋には色を入れない (色を変えても焼き直しは要らない)
- 2D と 3D で同じ名前の関数を 1 つにするので、2D の物に 3D の値を渡したときの扱い (z は捨てる。回転は z だけ) を
  RMTween.h・ヘルプに書いた
- ROADMAP 6 (道に沿って動く) はこの TweenMath (曲線・往復) を使う
