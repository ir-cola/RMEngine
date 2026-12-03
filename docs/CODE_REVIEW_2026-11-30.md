# コードの確かめ (2026-11-30)

エディター本体 (src) とプラグインを 1 つずつ、コードを読んで確かめた結果。動かしての確認はしていない (未確認)。
書き方: `[重さ] ファイル:行 何が起きるか。直し方の案`。「既知」は TEST_LIST の computer use で見つけた不具合の原因。
行番号は 2026-11-30 の main (ee26061) のもの。

## 先に直したいもの

- [重大] game_x_particles/runtime/ParticleDraw.cpp:81-84 「始めから出す」を外して fx.Emit(30) (説明書どおり) で粒が出ない。 → 0.0.69 で直した。
- [重大] src/editor/assets/AssetPanel.cpp:826 アセットのパネルの描画中に Delete・Ctrl+Shift+N・名前変更・ドロップをすると、解放済みの一覧を読む (化ける・落ちる)。 → 0.0.69 で直した。
- [重大・既知] game_x_animation_tab/editor/AnimationTab.cpp:466-474 「＋ レイヤー」で落ちる。 → 0.0.69 で直した。
- [重大・既知] ナビの指紋に動く物と全エンティティの id が入る → Play で「古い」、ゲームの中の焼き直しが 0.25 秒ごとに走ってカクつく。 → 0.0.69 で直した。
- [中] game_production/editor/GameSoftware.cpp:462 Play 中に保存すると Play 中だけの設定がファイルに残る。 → 0.0.69 で直した。
- [中・既知] src/core/UndoHistory.cpp セーブポイントが無く、Undo で戻しても未保存のまま。 → 0.0.70 で直した。
- [中・既知] src/core/asset/AssetFiles.cpp:229 と src/platform/Shell.cpp:169 区切りの混ざったパス → サブフォルダの物はシーンもアセットも消せない。 → 0.0.70 で直した。
- [中] space3d/runtime/Renderer3D.cpp:1353 骨で動くモデルの影が T ポーズのまま。 → 0.0.69 で直した。

## src/core
[中・既知の原因] core/UndoHistory.cpp:183,195,153-154 Undo/Redo/合流 (NoOp pop も) が必ず Modified() → EditorScreen.cpp:324 で SetDirty(true) のみ。保存位置の記録が無い。直し: 保存時点の通し番号を持ち AtSavePoint で dirty を決める。保存位置のエントリーには合流させない。 → 0.0.70 で直した。
[中・既知の原因] core/asset/AssetFiles.cpp:229 FullPath / :231 MetaPath が root / PathFromUtf8("Scenes/Main.rmscene") で '/' 混在 → SHCreateItemFromParsingName 失敗 (シーン削除・サブフォルダのアセット削除)。直し: make_preferred。 → 0.0.70 で直した。
[小] core/reflect/FieldCommand.cpp:83-86 と Data.cpp:309 入れ子の構造体のキーが別の種類の値 (kept) で残っていると、中の欄を編集しても保存で元の値に戻る (親の kept が優先)。直し: Apply で途中の階層も ForgetKept / ForgetEnum。 → 0.0.74 で直した。
## src/base 確かな不具合なし (PathFromUtf8 は '/' を直さない)
## src/game 確かな不具合なし
## src/ui
[既知] TextEdit に Undo が無く、EditorScreen.cpp:1062 がフォーカス中は履歴の Undo を呼ばない → Ctrl+Z が何もしない。直し: フォーカス中も履歴 Undo を呼び、欄を新しい値に揃える。
## 範囲外の参考
game_production/runtime/Input.cpp:233-236 InFront() は同じプロセスの窓なら前とみなし、キーは GetAsyncKeyState で読む → ゲーム設定の窓の Enter がゲームに届く (既知の原因)。

## src/platform
[中・既知] platform/Shell.cpp:169 MoveToRecycleBin が '/' 混在パスで SHCreateItemFromParsingName 失敗 → サブフォルダのアセットはシーンに限らず消せない。ShowInExplorer も同じ。直し: 入口で lexically_normal().make_preferred()。 → 0.0.70 で直した。
[小] platform/SystemInfo.cpp:107 GetAncestor(GA_ROOT) で持ち主のある窓 (デバッグの窓) が返る → モニター一覧の「窓がある」印がずれる。直し: GA_ROOTOWNER。 → 0.0.74 で直した。
## src/editor/app
[中・既知の原因の 1 つ] editor/app/ScreenWindow.cpp:319 RequestRedraw の連鎖が 4 フレームで止まり、カウンターは OnInput でしか戻らない → Worker の post やタイマーの後の RequestRedraw も次の入力まで無視 (ナビの焼き進み表示など)。直し: 外から起きたフレームではカウンターを戻す。 → 0.0.70 で直した。
[小] editor/app/App.cpp:284-307 Hub のプラグイン一覧の読み込み完了 post が Invalidate しない → 「読んでいます…」がマウスを動かすまで残る。 → 0.0.74 で直した。
## src/editor/shell
[中・既知系] EditorScreen.cpp:324 履歴の変化で SetDirty(true) だけ → 別ウィンドウに出したインスペクターでの編集でメインのシーン / ゲームビューが古いまま、逆も。直し: SetOnModified で RedrawAll。 → 0.0.70 で直した。
[中・既知の原因] EditorScreen.cpp:324 + UndoHistory: セーブポイントが無く Undo でも未保存のまま。 → 0.0.70 で直した。
[中・既知の原因] EditorScreen.cpp:1063 フォーカス中は HandleShortcuts が return し、TextField (Widgets.cpp:1353-1376) は A/C/X/V しか扱わない → Ctrl+Z/Y が誰にも届かない。 → 0.0.70 で直した。
[中・既知の原因] ShapedWindow.cpp:86-88 ゲームの設定の窓は HandleShortcuts を通らない → Ctrl+Z / Ctrl+S が効かない。直し: OpenToolWindow で包む。 → 0.0.70 で直した。
[中] EditorScreen.cpp:1404-1405 アセットの名前変更で使えない名前を Enter → エラーの窓が同じフレームの同じ Enter で閉じ、見えない。直し: 開いたフレームではキーを受けない。 → 0.0.70 で直した。
## src/editor/dock 確かな不具合なし

## src/editor/assets
[重大] AssetPanel.cpp:826 (903-906/951/1068/1089) 描画中に Delete / Ctrl+Shift+N / 名前変更 Enter / フォルダへのドロップで lib_ を変える → entries (span) が Index::Set の move で解放され、同じフレームの残りのタイルが解放済みを読む。直し: 保留してループ後に実行、または RequestRedraw して return。
[中・既知] AssetPanel.cpp:869/1076, AssetLibrary.cpp:279 名前の入力で拡張子まで選択 → 拡張子が消える。直し: 拡張子の前だけ選ぶ / 無ければ足す。 → 0.0.70 で直した。
[中] AssetLibrary.cpp:309-331 Move: フォルダ A と A/x を一緒に動かすと失敗や A の外へ。Delete (398-402) の除外が Move / CanMoveInto に無い。 → 0.0.70 で直した。
[中] AssetLibrary.cpp:404-417 Delete: サブフォルダのアセットの削除も混在区切りのパスで失敗する見込み (シーン削除と同じ型)。直し: Shell.cpp で make_preferred。 → 0.0.70 で直した。
## src/editor/export
[既知] Exporter.cpp:241/217 出力パス末尾の空白を取らない。
[既知] 文字化けの原因は Process.cpp:25-37 (出力全体で UTF-8 判定 → だめなら OEMCP) 推定。
## src/editor/project 確かな不具合なし (新規作成の保存先の末尾空白も同型の推定)
## src/editor/plugin 確かな不具合なし
## src/editor/hub
[小] HubScreen.cpp:882 AskLimitedPlugins: 前提の一部がエンジンに無いと一部だけ入れて開く (AskBlockingPlugins と扱いが違う)。 → 0.0.74 で直した。
HubSettings.cpp 問題なし

## src/editor/widgets
[中・既知の原因] widgets/Widgets.cpp:1316-1327 Tooltip 幅 min(420, 文字幅+20)・高さ 28 固定で折り返さず「…」、Viewport に収めない → 長いヒントが切れ、右端で窓の外へはみ出す。 → 0.0.70 で直した。
[中・既知の原因] Widgets.cpp:1353-1377 + EditorScreen.cpp:1063 Ctrl+Z がフォーカス中にどこにも届かない。 → 0.0.70 で直した。
[小・既知の一因] Widgets.cpp:1252/1268-1270 BlendPlot の ▼ の当たり (midY-31〜-13) と絵 (midY-18〜-8) がずれ、下半分を押しても掴めない。 → 0.0.74 で直した。
[小] Widgets.cpp:1197-1207 BlendPlot の固定範囲の鍵が ID スタック無しの "plot" で共有、anyHeld はどこかの部品の押下で true → 混ぜる状態が 2 つ以上でドラッグすると、ほかの図の点が飛ぶ。 → 0.0.74 で直した。
## src/editor/inspector
[中] inspector/Inspector.cpp:92-102/392 複数選択で値の違う文字の欄に打って Esc → 全部「—」になる。数の欄は打った値が残る。 → 0.0.70 で直した。
[中・既知の原因] core/reflect/Data.cpp:176/211 (Inspector.cpp:378) 小数 1 桁の float の切り捨ての補正 1e-6 が小さすぎ → 33.3 が 33.2 (データも 33.2 に)。直し: 相対の補正。 → 0.0.70 で直した。
[小] Inspector.cpp:222-224 EntityRef の欄がシーンの一覧の行のドラッグも受ける → シーンのハッシュが入り「(見つかりません)」。 → 0.0.74 で直した。
## src/editor/tree
[中・既知の原因] tree/TreeView.cpp:382-386/539 右クリックで SelectOnly → SelectionChanged → GameSoftware の SceneListSource がシーンを開く。直し: 理由を渡す。 → 0.0.70 で直した。
## src/editor/console
[小] console/ConsolePanel.cpp:332 改行を含むログが上下の行に重なる。 → 0.0.74 で直した。
## src/editor/help 確かな不具合なし
## src/editor/lang
[小] lang/Lang.cpp:44-48 Tr のキャッシュを項目数が変わったときしか捨てない → ダウンロードしたプラグインの en.json が同じキーを上書きすると古い英語が出続ける。 → 0.0.74 で直した。

## game_production
[中] editor/GameSoftware.cpp:462 Play 中に保存 (Ctrl+S・自動保存) すると Play 中だけの設定が .rmpf に書かれ、■ 後もファイルに残る (未保存の印は消える)。Play 中の書き出し (:550) も Play 中の値。直し: Running() 中は settingsBeforePlay_ を使う。 → 0.0.69 で直した。
[中・既知の原因] editor/GameScripts.cpp:48 + runtime/Input.cpp:333 キーを GetAsyncKeyState で全部読み、InFront は同じプロセスの窓なら通す → 設定の窓・インスペクター・コンソールで打ったキーもゲームに届く。直し: エディターの欄にフォーカスがある / ゲームビューが前に無いときはキーも落とす。 → 0.0.70 で直した。
[小] editor/GameSoftware.cpp:1520 一時停止中に押したキーが再開の最初のフレームで「押した」になる (TogglePause で StartInput を呼ばない)。 → 0.0.74 で直した。
[小・既知の原因] editor/GameSoftware.cpp:2880/2947 右クリックで行が選ばれると sceneToOpen_ が入り、左ボタンが離れているのですぐ開く。直し: 左クリックのときだけ。 → 0.0.74 で直した。
[小・既知の原因] editor/GameSoftware.cpp:881 + runtime/Scene.cpp:616 ComponentTypesIn がシーン設定 (settings) を見ない → 天候が書き出しに入らない・UsedPlugins からも抜ける。 → 0.0.74 で直した。
[小・既知の原因] editor/DebugPanel.cpp:66/289 0xF0-0xF6 (IME のキー) を GetAsyncKeyState で読み「押したまま」に。Input.cpp:333 も同じでゲームの AnyPressed が拾うことがある。DIP は DebugPanel.cpp:270 の c.In() がデバッグの窓の入力。 → 0.0.74 で直した。
[小] editor/GameSoftware.cpp:1494/1308 「セーブを消す」が input.json を残す → 一度 SaveBindings すると設定で変えた割り当てが Play に効かない。 → 0.0.74 で直した。
[小] runtime/Scripts.cpp:1004 TellOnce の told が Play のたびに空にならない → 2 回目以降の Play で知らせが出ない。 → 0.0.74 で直した。

## space3d
[中] runtime/Renderer3D.cpp:1353 Compute Shader で骨を掛けた物の影が T ポーズのまま (emitCasters が deform を渡さない)。ブレンドシェイプも影に出ない。直し: AddDraw(..., bones, deform)。 → 0.0.69 で直した。
[中] runtime/Transform.cpp:120-143 FromWorld: 自分の Y / Z が負のスケールのとき、ワールドの回転・スケールを打ち直すと 180° 跳ぶ / 鏡写しが外れる (SetWorldRotation も)。 → 0.0.71 で直した。
[中] editor/Gizmo.cpp:299-301 平行投影では回転ギズモの球の内側ドラッグが回らない / でたらめに回る (RayAt().dir の差が 0)。直し: origin の差かビューの右。 → 0.0.71 で直した。
[小] runtime/Fbx.cpp:1104 スキンがあり Vertices の無い Geometry の FBX でヌル参照 → 読み込みスレッドで落ちてエディターごと終わる。 → 0.0.74 で直した。
[小] runtime/MeshLoader.cpp:138/:89 閉じる直前の読み込み開始で取り消しが上書きされ、大きなモデル 1 つを読み終わるまで待たされる (ロックなし)。 → 0.0.74 で直した。
[小] runtime/Renderer3D.cpp:1118 約 419 万頂点を超える骨付きメッシュで Dispatch X > 65535 → 変形されない。 → 0.0.74 で直した。
## theme_seasons
[中・既知の原因] editor/Seasons.cpp:139/158 雪だるまが作業領域の右下に決め打ち・不透明白 → アセットのスライダー (白いつまみ) が見えない。Slider は KeepOrnamentOff を呼ばない。 → 0.0.71 で直した。
[中] Seasons.cpp:133/158 クリスマスの吹きだまり (不透明白 18-39 DIP) がステータスバー (24 DIP) を覆い、「保存済み」「未保存の変更があります」が読めない。Hub の下の行も。 → 0.0.71 で直した。
[中] widgets/OrnamentPicture.cpp:28 止まった絵でも毎フレーム パネル数ぶん PathGeometry を作り直す。キャッシュ 4 件・鍵に窓の位置 → 重い。 → 0.0.71 で直した。
[小] ScreenWindow.cpp WM_MOVE を処理しない → 窓を動かしても雪だるまが古い位置に。 → 0.0.74 で直した。
[小] themes/winter.json・summer.json ステータスバーの文字のコントラスト 2.05 / 2.17。 → 0.0.74 で直した。
## theme_explore / theme_gaming
[中] HubScreen.cpp:375 Hub の本文が強さ 1 の背景の上 → ゲーミングの太陽・地平線、火山の火口で文字のコントラスト 2〜3 (既知の読みにくさの原因)。 → 未: 見た目の決めごと (Hub の本文を板の上に置くと、探検・ゲーミングの絵が Hub から見えなくなる)。ユーザーに聞く。 → 0.0.73 で直した。
[小] 動くテーマ中は全窓が 30 fps で描き続ける (設計どおり、重さの元)。
## theme_mycolor
[小] editor/MyColor.cpp:58 保存ファイルにキーが欠けると、その色が不透明な黒 (テーマの色に重ねていない)。 → 0.0.74 で直した。
[小] MyColor.cpp:129 数値のドラッグ中に毎フレーム保存 (1 秒に数十回の書き込み)。 → 0.0.74 で直した。
## theme_colors / theme_paper 確かな不具合なし

## game_ui
[中・既知の原因] editor/UiView.cpp:734-745 範囲選択の結果が TreeView の保留 (TreeView.cpp:116/162-176) 経由で次のフレームに当たり、そこで RequestRedraw しない → インスペクターがマウスを動かすまで古い。直し: 保留を当てたとき RequestRedraw。 → 0.0.71 で直した。
[中] UiView.cpp:467-470 文字を直接打っている途中で対象がツリーから消えると、変更が Undo に積まれず未保存にもならないまま残る (憲法 7)。 → 0.0.71 で直した。
[小] UiView.cpp:700-711/764 押してすぐドラッグすると前に選んでいた物が動く (選択の反映が階層パネルを描くまで遅れる)。 → 0.0.74 で直した。
[小] UiView.cpp:274/1135 道の点を選んだ後に別の「道」の物を選ぶと、「点を消す」が新しい物の同じ番号の点を消す。 → 0.0.74 で直した。
[中] runtime/UiRenderer.cpp:726-741 エディターで 2 回目以降の Play で動画が途中から / 終わりの絵のまま (VideoPlayer を使い回す)。 → 0.0.71 で直した。
[小] runtime/UiControls.cpp:118/153-158 IME ひらがなでは「ー」「。」になり、整数 / 数の欄に負の数・小数が打てない。 → 0.0.74 で直した。
[小] runtime/UiService.cpp:496-510 整数の変数の足す / 入れるで、下限・上限が小数だと round の後で越える (上限 2.5 → 3)。 → 0.0.74 で直した。
[小] runtime/UiLayout.cpp:496-502 + UiService.cpp:100-136 ホイール・ドラッグ・溝の押下が手前の窓に隠れた奥のスクロールにも効く。 → 0.0.74 で直した。
[小] runtime/ScriptUi.cpp:113-124 SwitchTo / Show にキャンバスの中のキャンバスの名前を渡すと全部隠れる (IsWindow を見ない)。 → 0.0.74 で直した。

## game_x_navigation (+ navigation_x_3d / navigation_x_physics / tilemap_x_navigation の指紋)
[重大・既知の原因] navigation_x_3d/runtime/Register.cpp:65-81, navigation_x_physics/runtime/Register.cpp:40-48/65-74, game_x_navigation/runtime/NavScene.cpp:595-597 指紋に動く物 (動く者の体・スクリプトで動くプレイヤー・Character・動く剛体) のワールド行列と全エンティティの id/active が入る → Play で動くと 1階 が「古い」、関係ない物を足すだけでも古くなり autoBake が走る。ゲームの中で焼き直す設定だと 0.25 秒ごとに焼き直して群れを作り直しカクつく、横のナビでは跳んでいる途中の者が地面に戻される、Play 中は UI スレッドで最大 400 万マスの網を 300ms ごとに作り直す。直し: RulesOf で skip の物を外す、id を混ぜない。 → 0.0.69 で直した。
[小] templates/nav_3d Main.rmscene のプレイヤーに NavAgent も Character も無い → 体のメッシュが焼き込まれ開始位置に穴。直し: 「入れない」を付ける。 → 0.0.74 で直した。
[中] tilemap_x_navigation/runtime/Register.cpp:139-146 TilePrint が指紋のたびにタイルセットのファイルを全部読む (約束違反) → UI スレッドで 300ms ごとにディスク読み。 → 0.0.70 で直した。
[小] runtime/NavWorld.cpp:1024 横の動く者の Stop で一歩の途中 (跳ぶ・落ちる途中) に宙で止まる。 → 0.0.74 で直した。
[小] runtime/NavWorld.cpp:732-733 穴をあけない障害物も群れの枠を使う → 動く者が置けず「外か上限」。 → 0.0.74 で直した。
[小] editor/NavPreview.cpp:56-57 static cache が Play のたびに増える (消されない)。 → 0.0.74 で直した。
## navigation
[中・既知の原因] runtime/SideNav.cpp:83-84/102-112 立てる判定の体の箱が隣の列も見て段差の手前が立てない、歩くつながりは i±1 だけ → 段差・坂で組が分かれ「行けません」。直し: 体の下端を足元+段差に、つながりを i±(ceil(r/s)+1) に。 → 0.0.71 で直した。
## navigation_x_2d
[小] editor/PolygonTool.cpp:70-73 点のドラッグ中に Ctrl+Z → 書き換えた点が Undo に積まれず残る (憲法 7)。 → 0.0.74 で直した。
## navigation_x_animation / navigation_x_3d (NavFill) / navigation_x_physics (指紋以外) 確かな不具合なし
(未確認の疑い: Play 中に焼き終わると ApplyPending の Undo が Play のコピーに向かうかも)

## tilemap
[中] tilemap/runtime/Tileset.cpp:76 NewSourceId + game_x_tilemap/editor/TilePanel.cpp:291-293 絵の元を消して足すと同じ番号が使い回され、前の番号で塗ったマスが新しい画像で描かれ、消した元の当たり・仕掛け・オートタイル・動き (t.tiles) も効く。直し: 使った番号を使い回さない / 消すとき TileInfo も消して知らせる。 → 0.0.71 で直した。
## game_x_tilemap
[中・既知の原因] game_x_2d/editor/EditorImages2D.cpp:84/109 1 回目は reading=true の前に RequestAnimation 判定 → 「画像を読んでいます…」が残る (シーンビュー・パレットも)。 → 0.0.71 で直した。
[中・既知の原因] templates/tilemap_2d/Assets/Tiles/tiles.png 列 4-7 行 0 + Tiles.rmtileset:53-71 ベルトの絵の矢印が「<」で、運ぶ向き (+2 右) と模様の流れ (右) と逆。直し: 4 コマを左右反転し順を 7,6,5,4 に。 → 0.0.71 で直した。
[小] editor/TileTool.cpp:101-104 ドラッグ中にショートカットで ▶ すると書いた区画が Undo にも未保存にも残らないまま (憲法 7)。直し: Reset 前に before_ に戻す。 → 0.0.74 で直した。
[小] runtime/TileStream.cpp:223 (TileStream.h:43) 書き出したゲームで区画を読む範囲がカメラから半径 3 区画固定 → ズームアウトで画面端が空 (エディターの Play では出ない)。 → 0.0.74 で直した。
## tilemap_x_physics
[中] runtime/TileColliders.cpp:40-45/121 ベルトを X で反転して置いても運ぶ向きが変わらない (反転ビットを見ない)。すり抜け床の反転・回転も上向きのまま。 → 0.0.71 でベルトは直した (反転で逆向きに運ぶ)。すり抜け床の反転・回転は未 (物理の一方通行の向きが要る)。

## climate
[中] climate/runtime/Climate.cpp:489-490 マスの大きさを粗→細に変えると kMaxPaintCells (2048) で切られ、塗った所の東と北の端が黙って消える (3 層とも)。直し: 入りきらない大きさは断って知らせる。 → 0.0.71 で直した。
[小・既知の原因] climate/editor/ClimateTab.cpp:467-472/519 ペンのダブルクリックで閉じると最後の点が二重 → 見た目 3 点が実は 4 点、右クリックで消すと見た目 2 点の線。直し: 近い点は捨て、守りは重ならない点で数える。 → 0.0.74 で直した。
(エリアの大きさは全体の大きさ・境目は内側で、線と計算は一致)
## weather / weather_x_climate
[中・既知の原因候補] weather_x_climate/runtime/Register.cpp:24, weather/runtime/Weather.cpp:410, WeatherDraw.cpp:143 雨か雪か・積もる所を地面ではなくカメラの高さで聞いている → エリアの真上でも雨になる等。見本は y=0 で計算するので地面の雪と降る粒が食い違う。 → 0.0.71 で見本もカメラの所で聞くようにした (見本と粒が食い違わない)。→ 0.0.80 で直した: 濡れと積雪の地図のマスは、ゲーム制作 × 3D の口 `ground` に答える者 (地形) がいれば、マスの地面の高さで気温を聞く (`weather_x_climate/runtime/Register.cpp` の `PlaceCells`。答える者がいない・地面の無いマスはカメラの高さのまま)。降る粒の格子とエディターの「はじめから積もっている雪」の見本は、まだカメラの高さ (docs/TERRAIN.md 12 章の段階 3)。
[中・既知の原因候補] WeatherDraw.cpp:141-148 + Falling.cpp:176 エディターの見本の積雪地図が原点の ±64 m に固定、地図の外は端のマスの値が続く → エリアが端にかかると東側すべてに雪。 → 0.0.71 で直した。
[中] Weather.cpp:97-99 TargetOf: シーン全体の空のはずが、カメラの所の雪の割合・倍率で降水量を割る → 砂漠に入ると空全体の雨雲が薄れ、雷も止まる。 → 0.0.71 で直した。
[中] Weather.cpp:97-103 Play していないときは隠れた「雪にする」で霧・空が決まり、粒は気温で決まる → 15 ℃ で「大雪」を選ぶと雪の霧の中を雨が降る。 → 0.0.71 で直した。
[小] Weather.cpp:130 フェードの始まりが場所込みの値 → 雨雲の下で SetWeather(快晴) すると雨雲の無い所にも降る。 → 0.0.74 で直した。
[小] WeatherDraw.cpp:166-173 雪片が止まる高さに地図で一番深い積雪を全部の場所で使う。 → 0.0.74 で直した。
[小] WeatherDraw.cpp:102/116/501 雨粒の見た目の強さに最大の量を使う → 遠くの嵐の雨雲で近くの小雨も太い筋。 → 0.0.74 で直した。
[既知の原因・範囲外] src/core/reflect/Data.cpp:176/211 float を double にして trunc(v*10+1e-6) → 33.3f が 33.2 と表示され、確定すると 33.2 で保存。 → 0.0.70 で直した。
## weather_x_physics 確かな不具合なし

## game_x_animation_tab
[重大・既知の原因] editor/AnimationTab.cpp:466→474 「＋ レイヤー」: Edit 後も ctl は古い controller_、layer_ = size()+1 で同じフレームの ctl.layers[li] が範囲外 → 落ちる。直し: 足したらこのフレームは return / li を確かめる。
[中・既知の原因] AnimationTab.cpp:241/828/850 3D のプレビューがあると run が null でなく、▼ を毎フレーム RunParam で上書き・編集も切る → ▼ がドラッグできない。直し: markerEditable = !playing、動かしたら SetRunParam。 → 0.0.71 で直した。
[中] AnimationTab.cpp:375-401 / 717-729 パラメーター名・状態名の変更が 1 打ごとにルールへ反映 → 空にする途中で参照が "" (どこでも) に、別の既存の名前を通ると無関係なルールまで書き換わる。直し: 確定時に 1 回だけ、空・重複なら書き換えない。 → 0.0.71 で直した。
## animation3d
[中] runtime/Spring.cpp:99-108 枝分かれする揺れの鎖で親を子の数だけ回す → 最後の子にしか合わない・根の骨も回る。 → 0.0.71 で直した。
[中・既知の原因] editor/ClipStrip.cpp:250 + space3d/runtime/MeshFile.cpp:69 Auto の座標系が depth {0,0,-1} → glTF / Mixamo の顔の向き +Z がエンジンの -Z、「前へ -0.80 m」・Forward() が後ろ向き。 → 未: 直すと Auto で取り込んだ今のモデルが全部 180° 回る (前を向く印・ルートの動きの向きも)。.meta の移し替えと一緒に、ユーザーに聞く。案: BasisOf の Auto を {{0,1,0},{0,0,1},false}。 → 0.0.72 で直した。
(クリップの帯のクリック位置: ClipStrip.cpp:337-346 では s.cursor が入るはずで、原因は入力の経路側の疑い・未確認)
## game_x_animation
[中] runtime/AnimationSystem.cpp:276/296 + animation_x_physics/runtime/Register.cpp:25 足の IK の光線を ParallelFor から呼び、FindWorldOf が unordered_map に同時に挿入 → データ競合 (地面の IK 2 体以上・物理の最初の刻みの前)。 → 0.0.71 で直した。
[中・既知の原因候補] AnimationSystem.cpp:217-233 + AnimatorRun.cpp:206-212/235 状態とルールがあると最初のフレームの EnterState(0) が Start で呼んだ PlayClip を上書き → Clip() が状態 0 のクリップ (空なら "")。 → 0.0.71 で直した。
[小] AnimatorRun.cpp:81/119-123 間引き・見えないフレームで dirty を消費して姿勢を作らない → 画面外で SetBlendShape / SetTime しても映ったとき古い姿勢。 → 0.0.74 で直した。
[小] 同じ所 間引き中は揺れる骨と IK のならしに作ったフレームの dt しか渡らず 1/2〜1/4 の速さ。 → 0.0.74 で直した。
## game_x_animation2d / animation 確かな不具合なし
## animation_x_physics 上の競合のみ

## space2d / game_x_2d
[中] game_x_2d/runtime/Camera2D.cpp:10 (+ space2d Transform2D.cpp:163 Decompose) 親の大きさ X=-1 だとカメラの回転が 180° → ゲームの絵が上下逆さま (シーンビューのカメラ枠 SceneView2D.cpp:890 も)。直し: Determinant<0 なら Y 軸から回転を取る。 → 0.0.71 で直した。
[小] Camera2D.cpp:11 + View2D.h kMinZoom=0.5 カメラの見える大きさがビューの高さ (DIP) を超えるとそれ以上広く映らない → エディターのゲームビューと書き出しの映る範囲が違う。直し: ViewOf では kMinZoom で切らない。 → 0.0.74 で直した。
[中] game_x_2d/editor/SceneView2D.cpp:263 (PickAt:250) Y で並べる物のクリック選択が描く順 (ySort/footY) を無視 → 手前のキャラではなく奥の木が選ばれる。直し: CollectDraws と同じ鍵。 → 0.0.71 で直した。
[中・既知の原因] game_x_2d/editor/EditorImages2D.cpp:131/156 画像を初めて頼んだフレームで reading=true の前に RequestAnimation 判定 → 「画像を読んでいます…」がマウスを動かすまで残る。直し: 156 の直後に RequestAnimation。 → 0.0.71 で直した。
## game_x_3d
[小] runtime/GameDraw3D.cpp:87-102 vs editor/SceneView3D.cpp:335-337 Transform の無いエンティティの環境光がエディターでは効き、書き出しでは効かない。 → 0.0.74 で直した。
[小] editor/SceneView3D.cpp:956,966,1002 vs GameDraw3D.cpp:106 ゲームビューの無地の色と影の濃さがテーマの色で、書き出し (kPlain・0.4) と違う。 → 0.0.74 で直した。

## physics
[中] runtime/PhysicsWorld.cpp:985-993 3D のキャラクターが動く床・ベルトに運ばれない (地面の速さの X/Z を捨てる。2D は足している)。 → 0.0.71 で直した。
[中] PhysicsWorld.cpp:996-998 (Sync:565) キャラクターとコライダーを同じエンティティに付けると自分の静的コライダーにぶつかって震える・浮く (追加のカプセルに「キャラクター」で起きる)。直し: owner が自分の物体を BodyFilter で外す。 → 0.0.71 で直した。
## particles
[小] runtime/ParticlePlayer.cpp:179/643 Stop 後の消えていく粒が寿命に関係なく 30 秒で打ち切られる。 → 0.0.74 で直した。
## game_x_particles
[重大] runtime/ParticleDraw.cpp:81-84/95/112 「始めから出す」を外して fx.Emit(30) (説明書どおり) で粒が出ない (Running が作られない)。逆に Running が消えた後の再生で、これまでの Emit の累計が一度に出る。
## particles_x_physics 確かな不具合なし
## audio
[小] runtime/Decoder.cpp:195-205 + AudioEngine.cpp:241-248 MP3 などの長い BGM のループの継ぎ目で音が飛ぶ・重なる (MF のシークが正確でない)。 → 0.0.74 で直した。
## game_x_audio
[小] runtime/AudioService.cpp:101-109 Play 中に音源の音・ループ・鳴らす先・距離を変えても鳴っている音が変わらない (説明と違う)。 → 0.0.74 で直した。
[小] AudioService.cpp:265/284-289 BeginPlay で Pause(true) した音源が二度と鳴らない。 → 0.0.74 で直した。

