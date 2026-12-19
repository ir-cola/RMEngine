# RM_Engine を Linux + Wine で動かす実験の結果

2026/12/17 17:20〜18:00 (Claude のクラウド環境で実施)

2026/12/19 追記: 自作の d2d1.dll でクリックで止まる問題を避け、**プロジェクトを作ってエディターを開けた** (下の「2026/12/19 の追記」)。
あわせて RMTests の時間を**訂正** (約 20 秒 → 約 4 分)。

## 結論 (先に)

| 項目 | 結果 |
|---|---|
| 計算のテスト (RMTests.exe) | **動く。** 対策を 3 つ入れると 1727 件中 1720 件が通る (約 4 分。**訂正 12/19**: 前は約 20 秒と書いていた)。残り 7 件は Wine の未実装などが原因 |
| エディター (RM_Engine.exe) の起動 | **Hub の最初の画面までは出る。** 日本語もきれいに出る。マウスのホバーにも反応する |
| エディターの操作 | Wine 9.0 のままでは最初のクリックで止まる。**12/19: その関数を足した d2d1.dll を自作して入れると、プロジェクトを作ってエディター (3D のシーンビュー) まで開けた。** ただし文字の一部が出ない |

~~「このやり方でエディターをクラウドで操作・確認する」のは、Ubuntu 標準の Wine 9.0 では現実的ではない。~~ (**12/19 に変更**: 自作の d2d1.dll で操作できるようになった。下の追記)
止まる原因の関数は Wine 11.0 には入っている (確認済み) ので、新しい Wine にすれば先へ進める見込みはあるが、
今回は試せていない (下の「試せなかったこと」)。
一方、**RMTests を Wine で流す (計算・シェーダーのコンパイルの確認) のは現実的**で、準備はセッションごとに約 1〜2 分、テストに約 4 分 (**訂正 12/19**: 前は「全部で 2〜3 分」)。

## 環境

- OS: Ubuntu 24.04.5 LTS (カーネル 6.18.44、Firecracker の仮想マシン)
- CPU: Intel Xeon 2.10GHz × 4 / メモリ 15 GiB / スワップなし
- `/dev/kvm`: **無い** (Windows の仮想 PC は無理) / `/dev/dri` (GPU): **無い**
- 描画: Xvfb (1920x1080x24) + Mesa llvmpipe (LLVM 20.1.2・OpenGL 4.5・CPU で描く)
- Wine: **9.0** (Ubuntu の `9.0~repack-4build3`、64bit だけ。wine32 は入れていない)

## インストールで困ったこと

1. **apt は問題なし** (Ubuntu のミラーは通る。wine 一式で約 40 秒)。
2. **Wine が起動直後に `free(): invalid pointer` で落ちた。** 原因は環境変数 `TMPDIR`
   (このクラウドでは `TMPDIR=/tmp` が入っている)。値が何でも、`TMPDIR` があると Wine 9.0 の ntdll が落ちる
   (gdb で `__wine_main` の中の free と確認・環境変数を 1 つずつ足して特定)。→ `unset TMPDIR` で直る。
3. **winetricks の `d3dcompiler_47` は使えない。** 取りに行く先 (download-installer.cdn.mozilla.net) が
   この環境のネットワーク設定で塞がれている (HTTP 403)。
   → 代わりに GitHub の Electron 公式の配布物 (`electron-v33.2.1-win32-x64.zip`) に入っている
   `d3dcompiler_47.dll` (Microsoft 製・10.0.22621.2428) を使った。GitHub のリリースのダウンロードは通る。
4. 外のネットに出られないので、Hub の「ダウンロードできるプラグインの一覧」は読めない (エラー 12007)。実験には関係なし。

## RMTests の結果

| 段階 | 通った / 全部 | メモ |
|---|---|---|
| そのまま (TMPDIR だけ外す) | 673 件 OK で**途中で落ちる** | 落ちた後 winedbg が止まったままになり、15 分の時間切れまで待たされた |
| + `LANG=C.UTF-8` | 同じ | ロケールはエディターの方に効いた (下) |
| + Microsoft の d3dcompiler_47 | 689 件 OK で途中で落ちる | シェーダーのテスト 16 件が通るようになった |
| + ソースの場所のリンク | **1720 / 1727 件 OK・最後まで走る (約 4 分。訂正 12/19)** | `rmtests_fixed.txt` |

「ソースの場所のリンク」: テストは `RepoRoot()` (= ビルドした PC の `C:\Users\akatu\Desktop\school\RM_Engine`) から
プラグインのテンプレートや見本を読む。Wine の C ドライブにその場所を作り、main を取り出したフォルダ (0.0.233・バイナリと同じ版) を
リンクした。途中で落ちていた (`Unhandled page fault ... 0x28`) のも、この読めないファイルが原因だった。

**残った 7 件の失敗と原因の見立て** (エンジンのバグではなく、Wine か今回の置き方のせい):

| テスト | 見立て |
|---|---|
| FolderWatch_WakesAndTellsWhenTheFolderIsGone | Wine のフォルダの見張り (ReadDirectoryChangesW) がフォルダが消えたことを知らせない |
| DebugPanel_MonitorsAndGpu | Wine ではプロセスのメモリ・ハンドル数が 0 で返る |
| Debugging_CrashInfo_AccessViolationAndThrow / Debugging_CrashReport_Writes | pdb を入れていないので関数名が出ない (ブランチに pdb を入れていない) |
| TerrainNav_TemplateIsBaked | テンプレートの指紋が違う。Linux で取り出した main は改行が LF で、Windows (CRLF) と中身が違うためと思われる (未確認) |
| TerrainFinish_Gray16PngRoundTrip | Wine の WIC が 16bit グレーの PNG を扱えない |
| TerrainFinish_PatchesDrawTheGroundAndCutHoles | GPU で地形を描いた結果が違う (Wine の d3d11 = wined3d + llvmpipe のせいと思われる) |

シェーダーのエラー (Wine 内蔵のコンパイラ): `Function "atan2" is not defined`、`unexpected KW_BUFFER`、
`Expected literal sample index`、`Loop unrolling is not implemented` など。Microsoft の d3dcompiler_47 で全部消えた。

## エディターの起動結果 (スクショの所見)

- `shot_10s.png` (ウィンドウマネージャー無しの Xvfb に直接): **Hub が出る。** 真っ黒・文字化け・クラッシュは無し。
  日本語 (Noto CJK) はきれい。テーマは「ウィンター」。エンジンのログの「描く GPU」は
  `NVIDIA GeForce GTX 470` と出るが、これは Wine が名乗る仮の名前 (本物の GPU は無い)。ただし、
  - 左上の**ロゴが出ない** → ロゴは Direct2D の ColorMatrix エフェクトで色を付けて描く (`Painter::ImageTinted`)。
    Wine 9.0 の d2d1 はこのエフェクトを作れない (`CreateEffect` が失敗し、何も描かずに戻る作り)。
  - **「開く…」ボタンの文字と、「プロジェクトがありません。…」の案内文が出ない。** どちらも「…」を含む。原因は未確認。
  - この形ではクリックがアプリに届かなかった (ウィンドウマネージャーが無いため)。
- 同じ起動で、最初のプラグインのインストールのうち「ゲーム制作 × 地形」「ゲーム制作 × ナビゲーション」が
  `Invalid name.` で失敗した → テンプレートに日本語のファイル名 (`ナビの範囲.rmnav`・`1階.rmnav`) があり、
  Linux 側のロケールが POSIX だったため。**`LANG=C.UTF-8` で直った** (それに頼る 7 個のプラグインも使えるようになった)。
- `shot_vdesktop_hub.png`: **Wine の仮想デスクトップ** (`wine explorer /desktop=rme,1920x1080 RM_Engine.exe`) の中で起動。
  窓に Wine の枠が付く。入力が届くようになった。
- `shot_vdesktop_hover_before_after.png`: マウスを載せると「オプション」が明るくなる (左が前・右が後)。**ホバーは動く。**
- `shot_vdesktop_after_click_frozen.png`: 「プラグイン」を**クリックした瞬間に止まる**。タブは切り替わらず、その後は
  どこにマウスを動かしても画面が変わらない (スクショの差が 0 画素)。

## 主なエラー

```
wine: Call from 00006FFFFFC7D3B8 to unimplemented function d2d1.dll.12, aborting
011c:err:seh:dispatch_callback ignoring exception
```

- RM_Engine.exe は d2d1.dll の関数を**番号で**読んでいる (1・2・12)。
- 12 番は **`D2D1ComputeMaximumScaleFactor`** (行列から一番大きい拡大率を出す関数)。Wine 9.0 の d2d1 には 11 番までしか無い。
  Wine 11.0 の d2d1 には 12 番としてこの関数がある (書き出しの表で確認)。
- 逆アセンブルで呼んでいる所は 1 か所 (`0x140084a1f`)。行列を作って拡大率を求め、それで割っている描画の処理。
  ソースにこの名前は無いので、SDK のヘッダーの中の関数から呼ばれていると思われる (どのヘッダーかは未確認)。
- 例外はウィンドウのコールバックの中で起き、Wine が「無視」して戻るので、描画が途中で抜けたままになり、
  その後は画面が更新されない (メインのスレッドはメッセージ待ちで生きている: winedbg のバックトレースで確認)。

## 試した回避策と結果

| 回避策 | 結果 |
|---|---|
| `unset TMPDIR` | ✅ Wine が起動するようになった |
| `LANG=C.UTF-8` | ✅ 日本語のファイル名のプラグイン 2 個 (+ それに頼る 7 個) が入るようになった |
| `WINEDLLOVERRIDES=winedbg.exe=d` | ✅ 落ちたときに winedbg で 15 分止まらなくなった |
| d3dcompiler_47 を Microsoft 製に (`d3dcompiler_47=n`) | ✅ シェーダーのテスト 16 件が通るようになった |
| ソースの場所をリンク | ✅ テストが最後まで走り、1720 / 1727 件通る |
| Wine の仮想デスクトップで起動 | ✅ クリック・ホバーが届く。❌ ただし最初のクリックで上の d2d1 で止まる |
| 新しい Wine (Kron4ek/Wine-Builds の 11.0) | ⏸ 取ってきて 12 番の関数があることは確認。**動かすのはこの環境の自動の安全判定で止められた** (非公式ビルドのバイナリを動かすため)。未実施 |
| DXVK (d3d11 を Vulkan 経由に) | ⏸ 取ってきたが試していない。止まる原因は d3d11 ではなく d2d1 なので、DXVK では直らない見込み |
| 解像度・色深度の変更 | 試していない (描画の崩れは無かったので不要と判断) |

`wine/run_wine_test.sh` には、上の ✅ の対策を入れた (TMPDIR・LANG・winedbg・仮想デスクトップ。
d3dcompiler とソースのリンクは環境変数 `D3DCOMPILER_DLL` / `RME_SRC` を渡したときだけ)。
**直したスクリプトを最初から通しで流し直してはいない** (各手順は手で 1 つずつ確かめた)。 → **12/19 に通しで流して確かめた** (下の追記)。

## このやり方で RM_Engine をクラウドで操作・確認するのは現実的か

- **RMTests (計算・シェーダーのコンパイル・物理など): 現実的。** 1727 件中 1720 件が Wine でも通り、約 4 分で終わる (**訂正 12/19**: 前は 20 秒と書いていた)。
  残る 7 件は Wine 側の理由がはっきりしているので、「Wine では落ちて当然」の一覧として除けば使える。
  ただし GPU で描いた結果を見るテストは、Windows の本物の GPU と同じとは限らない。
- **エディターの画面を操作して確かめる: Ubuntu 標準の Wine 9.0 では現実的ではない。** 最初のクリックで止まる。
  - 新しい Wine (11.0) なら止まる関数はある。ただし Direct2D のエフェクト (ColorMatrix など。ロゴ・ゲーム UI の影や
    ぼかし・画面の切り替えで使っている) が Wine 11 でどこまで動くかは分からない。
  - 次に試すなら: Wine 11 (公式の WineHQ のパッケージか、ユーザーが許可した配布ビルド) で、仮想デスクトップ + LANG + d3dcompiler の形で起動し、
    プロジェクトを作って 3D の画面まで進むか見る。
  - どちらにしても GPU が無いので描くのは CPU (llvmpipe)。3D の画面は遅いはずで、手触りの確認には向かない。
    見た目の大まかな確認 (並び・文字・パネルが出るか) まで、と考えるのがよい。

**セッションごとの準備の時間の目安** (今回の実測から):

| 手順 | 時間 |
|---|---|
| apt で wine・xvfb・フォント・imagemagick など | 約 40 秒 |
| Wine の初期化 (wineboot) | 約 15 秒 |
| d3dcompiler_47 を GitHub から (115 MB の zip から 1 ファイル) | 10〜20 秒 |
| mingw を入れて d2d1.dll を作る (12/19 から) | 数秒〜十数秒 |
| RMTests | **約 4 分** (訂正 12/19: 前は約 20 秒) |
| **合計** | **約 5〜6 分** (12/19 にまっさらな環境から通しで測って 6 分 26 秒。うちエディターのスクショ待ちが 2 分) |

## ファイル (`wine/out/`)

| ファイル | 中身 |
|---|---|
| `env.txt`・`glxinfo.txt` | 環境 |
| `steps.log`・`wineboot.log`・`windows.txt` | スクリプトの 2 回目 (TMPDIR だけ直した) の記録 |
| `rmtests.txt` | 2 回目の RMTests (673 件 OK で落ちた・CRLF のまま) |
| `rmtests_utf8_only.txt` | + LANG=C.UTF-8 |
| `rmtests_fixed.txt` | + d3dcompiler + ソースのリンク (1720 / 1727) |
| `rm_engine_wine.log` | 2 回目のエディターの Wine の出力 (ほぼ空) |
| `rm_engine_wine_vdesktop.log` | 仮想デスクトップで起動・クリックしたときの Wine の出力 (d2d1.dll.12) |
| `editor_posix_errors.txt` | 1 回目 (ロケールが POSIX) のエンジンのログの抜き出し (`Invalid name.`) |
| `editor_vdesktop.log` | エンジン自身のログ (`%LOCALAPPDATA%\RM_Engine\Logs\editor.log`。LANG を直した後なのでプラグインの失敗は無い) |
| `shot_10s.png`・`shot_120s.png` | ウィンドウマネージャー無しの Hub |
| `shot_vdesktop_*.png` | 仮想デスクトップの Hub・ホバーの前後・クリック後に止まった画面 |
| `shot_proxy_*.png`・`editor_proxy_project_created.txt` | 12/19: 自作の d2d1.dll で作ったプロジェクトとエディター |
| `run3/` | 12/19: まっさらな環境でスクリプトを通しで流した記録 |
| `run4/` | 12/20: 対策入りの exe・自作 d2d1 無し・書体の置き換え無し (RMTests はソースの場所違いで途中で落ちた) |
| `run5/` | 12/20: 対策入りの exe・自作 d2d1 無し・書体の置き換えあり・ソースの場所を合わせた (1762 / 1769) |
| `shot_1220_*.png` | 12/20: 書体の置き換えの前後 (Hub・新しいプロジェクトの窓・エディター)・前の exe に置き換えだけ入れた Hub |

## 2026/12/19 の追記: 自作の d2d1.dll でプロジェクトを作れた

### やったこと

止まる原因は「Wine 9.0 の d2d1.dll に 12 番の関数 `D2D1ComputeMaximumScaleFactor` が無い」ことだけだったので、
**その 1 関数だけを足した d2d1.dll を自分で作った** (`wine/d2d1_proxy/`)。エンジンのコードは変えていない。

- `d2d1.def`: 1〜11 番は `d2d1_wine.dll` (= Wine 本来の d2d1.dll の写し) へそのまま転送する。12 番だけ自前
- `proxy.c`: 12 番の中身。行列の 2x2 の部分が一番大きく伸ばす倍率 (最大特異値) を返す。20 行ほど
- `build.sh`: Ubuntu 公式の mingw (`gcc-mingw-w64-x86-64`) で作り、Wine の環境の system32 に入れる。起動のときに `WINEDLLOVERRIDES` に `d2d1=n` を足す
- 番号の並びは Wine 11.0 の d2d1 の書き出しの表と同じ (12 番 = D2D1ComputeMaximumScaleFactor) ことを確かめた
- 計算は手で確かめた: 変形なし → 1、横 2 倍・縦 3 倍 → 3、回転だけ → 1
- Wine の読み込みの記録 (`+loaddll`) で、自作の d2d1.dll が native として、その先の d2d1_wine.dll が builtin として読まれたことを確かめた

`run_wine_test.sh` にも入れた (apt で mingw も入れ、d2d1.dll を作って入れる)。出力先を `OUT_DIR`、Wine の環境を `WINEPREFIX` で変えられるようにした。
**12/19 にまっさらな Wine の環境で、スクリプトを最初から通しで流して確かめた** (`out/run3/`。6 分 26 秒・RMTests 1720 / 1727・
スクリプトが起動したエディターで「新規作成」を押して窓が開いた = `out/run3/shot_after_click_new_project.png`)。

### 結果

- 「新規作成」で「新しいプロジェクト」の窓が開く (`shot_proxy_new_project_dialog.png`)
- 白紙のテンプレートで「WineTest」を作り、エディターが開いた (`shot_proxy_editor_opened.png`・`editor_proxy_project_created.txt`)
  - `C:\users\root\Documents\WineTest\WineTest.rmpf`。作るまで約 3 秒、エディターが開くまでさらに約 3 秒
  - 3D のシーンビュー (格子と XYZ の軸)・メニュー・タブ・ヒエラルキー・インスペクター・コンソールが出る
  - 待っている間の CPU はほぼ 0%、メモリは約 440 MB

### まだおかしい所

| 症状 | 見立て |
|---|---|
| **文字が出ない所がある**: 入力欄の中身・テンプレートの一覧の多く・Hub のプロジェクトの名前と場所 (`shot_proxy_hub_text_missing.png`)・コンソールの警告の文・「開く…」ボタン・ヒエラルキーのシーン名 | 原因は未確認。見出しやボタンの多くは出る。怪しいのは、長い文字を「…」で切る設定 (`Painter::ShapedText` で `SetTrimming` に省略記号を渡す所) が Wine の DirectWrite で動かないこと |
| 入力欄の既定の文字 (`NewProject`・保存先) が見えない | 上と同じ。1 回目はこれに気づかず、打った文字が既定の文字の前に付いて `DocumentsZ:` という変な名前のフォルダにできた (消して作り直した)。今は欄を全部選んでから打っている |
| 新しいプロジェクトの窓の枠に白い線 | 未確認 (Wine の d2d1 の切り取りかレイヤーの描き方と思われる) |
| 左上のロゴが出ない | 前と同じ。Wine 9.0 に ColorMatrix エフェクトが無い |

### 結論の変更

- エディターの操作: **「Wine 9.0 では無理」→「自作の d2d1.dll を入れれば、プロジェクトを作ってエディターを開くところまではできる」に変更**
- ただし文字が一部出ないので、画面の確認は「パネルが並ぶか・3D が描けるか」程度まで。入力欄を使う操作は、見えないまま打つことになる → **12/20 に解決** (原因は書体。下の追記)
- 次に見るなら: ~~文字が出ない原因 (省略記号の設定を外すと出るか)~~ (12/20: 省略記号ではなく書体だった)、物を置いて 3D の描画 (影・空・仕上げ) がどこまで出るか

## 2026/12/20 の追記: エンジン側の対策を入れた exe の確認・文字が出ない原因は書体だった

別のセッション (Windows 用 MCP 開発) から、エンジン側で Wine 対策をした exe (wine-test 087b847。main ec0919a8 + 2 コミット・版 0.0.243) の確認を頼まれた。
変えた所は 2 つ: (1) `Painter.cpp` の `D2D1::ComputeFlatteningTolerance` を自前の計算にして、d2d1.dll の 12 番を呼ばなくした
(2) Wine の上では `SetTrimming` に省略記号を渡さない。

### (1) 自作の d2d1.dll 無しで止まらないか → **止まらない**

- 新しい exe が d2d1.dll から読むのは 1 番と 2 番だけ (objdump で確認)
- まっさらな Wine の環境で、自作の d2d1.dll を入れずに (`USE_D2D1_PROXY=0`、`d2d1=n` 無し) スクリプトを通しで流した (`out/run4/`)
- 「新規作成」→「新しいプロジェクト」の窓 → 「WineTest2」を作る → エディターまで、止まらずに進んだ。Wine の出力に `unimplemented` は 0 件
- → **自作の d2d1.dll はもう要らない** (スクリプトは既定で入れるままにしてある。この exe では入れても入れなくても同じ)

### (2) 文字が出るようになったか → **(2) だけでは出なかった。原因は書体**

- (2) の exe でも、前と同じ所の文字が出なかった (`shot_1220_dialog_before_font.png`・`shot_1220_editor_before_font.png`・`shot_1220_hub_before_after.png` の左)
- 出ない文字と出る文字を並べると、**出ないのは英数字か「…」を含む文字** (`WineTest`・`NewProject`・パス・「開く…」・「物理の見本 (3D)」・`Main`)、
  **出るのは日本語だけの文字** (「地形の見本」「見つかりません」「ローカル」) だった
- エンジンの書体は `Yu Gothic UI` (Windows の游ゴシック。`Painter::Init` の既定) で、Linux には無い。Wine の代わりの書体探しで、
  日本語は Noto CJK で描けても、英数字と「…」の代わりが見つかっていないと見立てた
- Wine の設定に「Yu Gothic UI → Noto Sans CJK JP」の置き換え (`HKCU\Software\Wine\Fonts\Replacements`) を足しただけで、**全部出た**:
  - Hub: 「開く…」・プロジェクトの名前と場所・「読み込み中…」・左下の「バージョン 0.0.243」・「プロジェクトがありません。…」の案内 (`shot_1220_hub_before_after.png` の右)
  - 新しいプロジェクトの窓: テンプレートの一覧 (3D のゲーム・物理の見本 (3D) …)・入力欄の既定の文字 (`NewProject`・保存先)・「参照…」・「作成されるフォルダ」 (`shot_1220_dialog_after_font.png`)
  - エディター: ヒエラルキーの「Main」と案内・コンソールのログと警告の文・Info / Warn / Error の数・ツールバーの「3D / 2D」「LOD」「形: 選択」「見え方: そのまま」・下の帯のパス (`shot_1220_editor_after_font.png`)
- **(2) が要らないことも確かめた**: 前の exe (0.0.233・(2) が入っていない) に書体の置き換えだけを入れても、Hub の「開く…」・名前・パス・バージョンが出た (`shot_1220_old_exe_with_font_only.png`)
  - ただし「DirectWrite が実際に字を切って省略記号を描く」場面 (エンジンの切り方が測り違えたとき) は試していない。そこで省略記号が描けるかは未確認

### スクリプトの変更 (`run_wine_test.sh`)

- 書体の置き換え (Yu Gothic UI → Noto Sans CJK JP) をいつも入れる
- `USE_D2D1_PROXY=0` で自作の d2d1.dll を入れない
- `RME_SRC_AT` で、テストがソースを読みに行く場所を変えられる。今回の exe は `RM_Engine\.claude\worktrees\wine-compat` でビルドされていて、
  前の場所にリンクしていたため run4 では RMTests が途中で落ちた (Wine とは関係ない)
- まっさらな環境で通しで流して確かめた (`out/run5/`: 5 分 53 秒。RMTests は **1769 件中 1762 件**が通り、落ちたのは前と同じ 7 件。
  Hub に文字が全部出て、「新規作成」で窓が開いた = `run5/shot_after_click_new_project.png`)
- ソースは main の ec0919a8 を使った (claude/wine-compat はリモートに無かった。違いは Painter.cpp の 2 か所だけなので、テストのデータには関係しない)

### まだ残っている所

| 症状 | 見立て |
|---|---|
| 新しいプロジェクトの窓の枠に白い線 | 未確認 (Wine の d2d1 の切り取りかレイヤーの描き方と思われる) |
| 左上のロゴが出ない | 前と同じ。Wine 9.0 に ColorMatrix エフェクトが無い |
| Hub の更新日時が「読み込み中…」のまま | 未確認 (日時を後から読む仕組みが Wine で終わらない?)。プロジェクトを開くのには困らない |
| Hub の行のダブルクリックで開かない (Enter では開く) | 未確認。xdotool の 2 回のクリックの間が長すぎた可能性もある |

### 別セッションへの提案

- **対策 (1) は残す価値がある** (Windows でも同じ値になる自前の計算で、Wine 9.0 で止まらなくなる)
- **対策 (2) は文字の問題には効いていなかった**ので、戻してよいと思う (Wine のときだけ違う道を通る分岐が 1 つ減る)。残すなら「省略記号の描画が Wine で動くか未確認のための保険」と書いておく
- 書体はエンジンを直さずに、Wine 側の設定 (このスクリプト) で済む。エンジン側でやるなら「Yu Gothic UI が無いときは別の書体を順に試す」だが、Windows では要らない
