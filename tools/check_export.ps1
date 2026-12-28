# 書き出しの検査 (設計 NewEngineBluePrint 11-b-2、憲法 5): テンプレートごとにプロジェクトを作り、
# 書き出し (RM_Engine.exe --export-template: ウィンドウなし)、ゲームを --smoke で起動する (見えない窓で数フレーム。画面には出ない。
# 終了コード 0)。書き出したフォルダも調べる: exe、Game.rmpak、.pdb がないこと、exe とスクリプトの DLL に
# この PC のパスがないこと。終了コード 0 = どのゲームも書き出せて、走った。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\check_export.ps1 [-Config Release] [-Part 1..4]
# -Part N は 4 つに分けたうちの N 番目だけを調べる (4 つを同時に走らせると早い。4 つ全部で、-Part なしと同じ検査)。
# 作業フォルダ (%TEMP%\rm_export_check_*) は、全部通ったら消す。失敗したときは調べられるように残す (次に走らせると作り直す)。
# Visual Studio (書き出しがリンクに使う) と、作ったエンジン (tools\build.ps1) が要る。
# エンジンのない別の PC (Windows Sandbox): docs/HOW_TO_TRY.md の「書き出したゲームを別の PC で」。
param([ValidateSet('Debug', 'Release')][string]$Config = 'Release', [ValidateRange(0, 4)][int]$Part = 0)

$ErrorActionPreference = 'Stop'
# 起動するゲーム (乗り物のエンジン音など) は音を出さない (音を混ぜる仕事はそのまま。装置へ出す音量だけ 0: 音の AudioEngine)
$env:RM_BENCH_MUTE = '1'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$engine = Join-Path $root "build\bin\x64\$Config\RM_Engine.exe"
if (-not (Test-Path $engine)) { Write-Host "check_export: エンジンがありません (先に tools\build.ps1): $engine"; exit 2 }
# (作業フォルダの名前にこのリポジトリの場所の印を付ける: worktree を並べて同時に走らせても、互いのフォルダを消さない。
# 印は場所で決まるので、走らせるたびに増えない - tests/Test.h の rmtest::TempPath と同じ考え)
$mark = ([BitConverter]::ToString([Security.Cryptography.MD5]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($root.ToLowerInvariant()))) -replace '-', '').Substring(0, 8).ToLowerInvariant()
# (組ごとに別のフォルダ: 終わった組が自分の分を消しても、まだ走っているほかの組の分は残る)
$work = Join-Path $env:TEMP $(if ($Part -gt 0) { "rm_export_check_${mark}_$Part" } else { "rm_export_check_$mark" })
$log = Join-Path $env:LOCALAPPDATA 'RM_Engine\Logs\editor.log'
if ($Part -gt 0) {
    # (同時に走るほかの組と、エディターのログを取り合わない)
    New-Item -ItemType Directory -Force $work | Out-Null
    $log = Join-Path $work "editor_$Part.log"
    $env:RM_BENCH_LOG = $log
}
# (組に分けて走らせるときは、ゲームのセーブのフォルダーを丸ごとは消さない: 同じ名前のゲームをほかの組が動かしている)
function In-Part([int]$n) { return $Part -eq 0 -or $Part -eq $n }

# 作者のプラグイン id: 検査するテンプレート
$templates = @(
    @('rm_engine', 'game_production', 'game'),
    @('rm_engine', 'game_x_2d', 'game_2d'),
    @('rm_engine', 'game_x_3d', 'game_3d'),
    @('rm_engine', 'physics', 'physics_3d'),
    @('rm_engine', 'physics', 'joints_3d'),
    @('rm_engine', 'game_x_navigation', 'nav_3d'),
    @('rm_engine', 'game_x_navigation', 'nav_2d'),
    @('rm_engine', 'game_ai', 'ai_3d'),
    @('rm_engine', 'game_x_terrain', 'terrain_3d'),
    @('rm_engine', 'easy_controls_x_3d', 'easy_3d'),
    @('rm_engine', 'easy_controls_x_3d', 'planet_3d'),
    @('rm_engine', 'easy_controls_x_2d', 'easy_2d'),
    @('rm_engine', 'easy_controls_x_2d', 'planet_2d'),
    @('rm_engine', 'tween_x_3d', 'tween_3d'),
    @('rm_engine', 'timeline', 'timeline_3d'),
    @('rm_engine', 'game_x_effects', 'effects_3d'),
    @('rm_engine', 'path_x_3d', 'path_3d'),
    @('rm_engine', 'vehicles', 'vehicle_3d'),
    @('rm_engine', 'animation_x_physics', 'ragdoll_3d'),
    @('rm_engine', 'decals_x_physics', 'decal_3d'),
    @('rm_engine', 'game_x_mesh_edit', 'slice_3d'),
    @('rm_engine', 'game_ui_x_3d', 'world_ui_3d'),
    @('rm_engine', 'game_dialog', 'dialog_sample'),
    @('rm_engine', 'debug_console', 'console_sample'),
    @('rm_engine', 'achievements', 'achievements_sample'),
    @('rm_engine', 'particles_x_2d', 'particles_2d'),
    @('rm_engine', 'genre_stg', 'stg_2d'),
    @('rm_engine', 'genre_puzzle', 'puzzle_2d'),
    @('rm_engine', 'genre_action', 'action_2d'),
    @('rm_engine', 'genre_rpg', 'rpg_2d'),
    @('rm_engine', 'genre_race', 'race_3d'),
    @('rm_engine', 'genre_action3d', 'action_3d'),
    @('rm_engine', 'accessibility', 'accessibility_sample'),
    @('rm_engine', 'pixel_art_x_2d', 'pixel_2d')
)
$failed = 0
# 起こしたもの (エンジン・書き出したゲーム) を、上限つきで待つ。-Wait は上限が無く、--smoke で固まると終了コードを
# 返さずに永久に待った (2026-12-04)。上限を超えたら止めて、終了コード -1 (= NG) にする。
function Wait-Limited {
    param([Parameter(ValueFromPipeline = $true)]$Process, [int]$Seconds)
    process {
        $code = -1
        if ($Process.WaitForExit($Seconds * 1000)) {
            $code = $Process.ExitCode
        } else {
            Write-Host "NG  $Seconds 秒で終わらなかったので止めました: $($Process.StartInfo.FileName)"
            try { $Process.Kill() } catch { }
            [void]$Process.WaitForExit(10000)
        }
        return [pscustomobject]@{ ExitCode = $code }
    }
}
# 書いたファイルにこの PC のパス (リポジトリ、書き出し先のフォルダ、ユーザーの) があるか。UTF-8 でも
# UTF-16 でも調べる。あればそのパス、なければ $null。
function Find-PcPath([string]$file, [string]$dir) {
    $bytes = [IO.File]::ReadAllBytes($file)
    $text8 = [Text.Encoding]::UTF8.GetString($bytes)
    $text16 = [Text.Encoding]::Unicode.GetString($bytes)
    foreach ($path in @($root, $dir, $env:USERPROFILE)) {
        if ($text8.IndexOf($path, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or $text16.IndexOf($path, [StringComparison]::OrdinalIgnoreCase) -ge 0) { return $path }
    }
    return $null
}

# (組 1 と 2: 見本を半分ずつ。3D の見本は、それを使う alt_enter と同じ組 4)
$turn = 0
foreach ($t in $templates) {
    $turn = 3 - [Math]::Max($turn, 1)
    if (-not (In-Part $(if ($t[2] -eq 'game_3d') { 4 } else { $turn }))) { continue }
    $dir = Join-Path $work $t[2]
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    $p = Start-Process -FilePath $engine -ArgumentList @('--export-template', $t[0], $t[1], $t[2], "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
    if ($p.ExitCode -ne 0) {
        Write-Host "NG  $($t[2]): 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
        continue
    }
    $game = Join-Path $dir 'Game'
    $exe = @(Get-ChildItem $game -Filter *.exe)
    if ($exe.Count -ne 1) { Write-Host "NG  $($t[2]): exe が 1 つではありません"; $failed++; continue }
    if (-not (Test-Path (Join-Path $game 'Game.rmpak'))) { Write-Host "NG  $($t[2]): Game.rmpak がありません"; $failed++; continue }
    if (@(Get-ChildItem $game -Filter *.pdb).Count -gt 0) { Write-Host "NG  $($t[2]): .pdb が入っています"; $failed++; continue }
    # 外のソフトのライセンスの文章 (LICENSES.txt): 音のあるゲームは stb_vorbis と立体音響のデータ (MIT KEMAR)、物理のゲームは Jolt Physics。
    $needs = @()
    if ($t[2] -eq 'game_2d' -or $t[2] -eq 'game_3d') { $needs += 'stb_vorbis'; $needs += 'MIT KEMAR' }
    if ($t[2] -eq 'physics_3d' -or $t[2] -eq 'joints_3d' -or $t[2] -eq 'terrain_3d' -or $t[2] -eq 'easy_3d' -or $t[2] -eq 'planet_3d' -or $t[2] -eq 'easy_2d' -or $t[2] -eq 'planet_2d' -or $t[2] -eq 'tween_3d' -or $t[2] -eq 'path_3d' -or $t[2] -eq 'vehicle_3d' -or $t[2] -eq 'particles_2d' -or $t[2] -eq 'ragdoll_3d' -or $t[2] -eq 'decal_3d' -or $t[2] -eq 'slice_3d') { $needs += 'Jolt Physics' }
    if ($t[2] -eq 'terrain_3d') { $needs += 'Recast Navigation' }
    if ($t[2] -eq 'nav_3d' -or $t[2] -eq 'nav_2d' -or $t[2] -eq 'ai_3d') { $needs += 'Recast Navigation' }
    $licenseFile = Join-Path $game 'LICENSES.txt'
    $licenses = if (Test-Path $licenseFile) { [IO.File]::ReadAllText($licenseFile, (New-Object System.Text.UTF8Encoding $false)) } else { '' }
    $lacking = @($needs | Where-Object { -not $licenses.Contains($_) })
    if ($lacking.Count -gt 0) { Write-Host "NG  $($t[2]): LICENSES.txt に $($lacking -join ', ') のライセンスがありません"; $failed++; continue }
    # exe (プロジェクトの、エンジンの) にこの PC のパスがない。UTF-8 でも UTF-16 でも調べる。
    $leak = Find-PcPath $exe[0].FullName $dir
    if ($leak) { Write-Host "NG  $($t[2]): exe にこの PC のパスが残っています: $leak"; $failed++; continue }
    # アクセシビリティの見本: 遊ぶ人の設定 (options.json: 色覚の補正 D 型・走るを切り替えに) を置いてから起動する。セーブの所は exe の名前
    # (Accessibility Sample) のもの。前からあったファイルは起動の後に戻し、無かったものは消す。
    $optionsFile = $null; $optionsBackup = $null; $optionsMade = $null
    if ($t[2] -eq 'accessibility_sample') {
        $optionsHome = Join-Path $env:LOCALAPPDATA $exe[0].BaseName
        if (-not (Test-Path $optionsHome)) { $optionsMade = $optionsHome }
        $saves = Join-Path $optionsHome 'Saves'
        New-Item -ItemType Directory -Force $saves | Out-Null
        $optionsFile = Join-Path $saves 'options.json'
        if (Test-Path $optionsFile) { $optionsBackup = [IO.File]::ReadAllBytes($optionsFile) }
        [IO.File]::WriteAllText($optionsFile, '{"kind": "rm_engine.player_options", "format": 1, "groups": {"accessibility": {"colorVision": "Deutan", "colorStrength": 100, "toggleActions": "Run"}}}', (New-Object System.Text.UTF8Encoding $false))
    }
    # 実績の見本: 1 回目は記録の無い所から始める (この PC の %LOCALAPPDATA%\<exe の名前>\Saves の achievements.json を消す)。
    $achievementsFile = Join-Path $env:LOCALAPPDATA "$($exe[0].BaseName)\Saves\achievements.json"
    if ($t[2] -eq 'achievements_sample' -and (Test-Path $achievementsFile)) { Remove-Item -Force $achievementsFile }
    $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
    if ($optionsFile) {
        if ($optionsMade) { Remove-Item -Recurse -Force $optionsMade -ErrorAction SilentlyContinue }
        elseif ($optionsBackup) { [IO.File]::WriteAllBytes($optionsFile, $optionsBackup) }
        else { Remove-Item $optionsFile -ErrorAction SilentlyContinue }
    }
    if ($r.ExitCode -ne 0) {
        Write-Host "NG  $($t[2]): ゲームが --smoke で失敗しました (終了コード $($r.ExitCode))"
        Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
        $failed++
        continue
    }
    # 起動のロゴ (既定: エンジンのロゴを出す): .rmpak に入り、ゲームが読んで GPU に上げられた (--smoke では見せない)。
    $splashLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
    if (-not $splashLog.Contains('起動のロゴ: 1 枚 (--smoke では出しません)') -or $splashLog.Contains('起動のロゴの絵')) {
        Write-Host "NG  $($t[2]): 起動のロゴ (エンジンのロゴ) を読めていません"
        Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
        $failed++
        continue
    }
    # 3D / 2D のテンプレートには BGM がある (Assets/Sounds/bgm.wav の 音源): それが入り (取り込みの設定と
    # 一緒に .rmsound に焼く)、ゲームが読んだ (game.log) - 聞こえたかどうかは別 (音の出ない PC もある)。
    $sound = ''
    if ($t[2] -eq 'game_2d' -or $t[2] -eq 'game_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        if ($gameLog -notmatch '音: 「bgm\.wav」を鳴らします' -or $gameLog -match '音: .*がありません') {
            Write-Host "NG  $($t[2]): BGM (bgm.wav) を鳴らしていません"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。BGM (bgm.wav) を読んで鳴らしました'
    }
    # アクセシビリティ (docs/ACCESSIBILITY.md): プラグインが入っていればどのゲームにも入る。見本はゲームの設定の既定の値
    # (揺れ 40%・動きを減らす・点滅 50%・BGM 30%・字幕) を書き出したゲームで読んで効かせ、スクリプトの字幕を出した。音のあるゲーム (game_2d) では、つなぎ (× 音) が
    # 遊ぶ人の音量を音のサービスに書いた (game.log)。
    if ($t[2] -eq 'accessibility_sample' -or $t[2] -eq 'game_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if ($t[2] -eq 'accessibility_sample' -and -not $gameLog.Contains('アクセシビリティ: 揺れ 40%・動きを減らす・音量 100 / 30 / 100%・文字 ×1.0・字幕 あり')) { $lacks += 'ゲームの設定のアクセシビリティの既定の値を効かせていません' }
        # 字幕: 見本のスクリプトが始めに rm::Subtitle::Show で出した物 (話す人の名前つき)。
        if ($t[2] -eq 'accessibility_sample' -and -not $gameLog.Contains('アクセシビリティ: 最初の字幕「案内: ようこそ。設定で字幕の大きさを変えられます」')) { $lacks += 'スクリプトの字幕 (rm::Subtitle::Show) が出ていません' }
        # 点滅 (見本の既定 50%) と色覚の補正 (置いた options.json の D 型): 見本のスクリプトの rm::Screen::Flash が光り、画面の一番最後に
        # 色の行列を掛けた (--smoke の見えない窓でも描く)。
        if ($t[2] -eq 'accessibility_sample' -and -not $gameLog.Contains('・点滅 50%・色覚の補正 D 型 100%・切り替え Run')) { $lacks += '遊ぶ人の設定 (options.json) の色覚の補正・押しっぱなし ↔ 切り替えを読めていません' }
        if ($t[2] -eq 'accessibility_sample' -and -not $gameLog.Contains('画面のフラッシュ: 光らせました (点滅の倍率 50%)')) { $lacks += 'rm::Screen::Flash が光っていません' }
        if ($t[2] -eq 'accessibility_sample' -and -not $gameLog.Contains('色覚の補正: 画面の最後に色の行列を掛けました')) { $lacks += '色覚の補正を画面に掛けていません' }
        if ($t[2] -eq 'game_2d' -and -not $gameLog.Contains('アクセシビリティ × 音: 遊ぶ人の音量 100 / 100 / 100%')) { $lacks += 'アクセシビリティ × 音 (遊ぶ人の音量) が入っていません' }
        if ($gameLog.Contains('options.json) を読めません')) { $lacks += '遊ぶ人の設定 (options.json) を読めていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound += '。アクセシビリティを読んで効かせました'
    }
    # ラグドールの見本: 骨のあるモデル (人形) を上げ、始めから崩れている人形 (全身) と、右腕だけ姿勢を追う人形の体を作った (game.log)。
    if ($t[2] -eq 'ragdoll_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $whole = [regex]::Match($gameLog, 'ラグドール: 「人形 \(始めから崩れている\)」が体 (\d+) 個で崩れます')
        $arm = [regex]::Match($gameLog, 'ラグドール: 「人形 \(右腕だけ・姿勢を追う\)」が体 (\d+) 個で崩れます')
        if (-not $whole.Success -or -not $arm.Success -or [int]$whole.Groups[1].Value -lt 10 -or $gameLog.Contains('箱で描きます')) {
            Write-Host "NG  $($t[2]): ラグドールの体を作っていません"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = "。人形が体 $($whole.Groups[1].Value) 個で崩れ、右腕だけの人形は体 $($arm.Groups[1].Value) 個 (上の端はアニメーションのまま)"
    }
    # ナビの見本: 焼いたナビメッシュを .rmpak から読み、敵のスクリプトが道を見つけた (game.log)。
    if ($t[2] -eq 'nav_3d' -or $t[2] -eq 'nav_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        if ($gameLog -notmatch 'ナビ: ナビメッシュ「.+」を読みました' -or $gameLog -notmatch '敵: プレイヤーまでの道が見つかりました') {
            Write-Host "NG  $($t[2]): ナビメッシュを読んで道を探していません"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。焼いたナビメッシュを読み、敵が道を見つけました'
    }
    # AI の見本: ルール (.rmai) を .rmpak から読み、見張りがプレイヤーを見て「追う」になり、仲間に知らせた。村人は「逃げる」(game.log)。
    if ($t[2] -eq 'ai_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        if ($gameLog -notmatch 'AI: 「見張り」が状態「追う」になりました' -or $gameLog -notmatch 'AI: 「見張り」が仲間 1 体に知らせました' -or
            $gameLog -notmatch 'AI: 「村人」が状態「逃げる」になりました') {
            Write-Host "NG  $($t[2]): AI が見て、知らせて、状態を変えていません"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。見張りが見て追い、仲間に知らせ、村人が逃げました'
    }
    # 地形の見本: 焼いた地形を .rmpak から読んで、区画を描いた。地形 × 物理 (つなぎ) が自動で入り、区画 16 個の高さの格子を
    # 物理に作った。スクリプト (TerrainWalker: RMTerrain.h・RMPhysics.h) のキャラクターが地面に立ち、光線が地面に当たった (game.log)。
    # 塗り分け (段階 4): 焼いた地形の SPLT を読み、スクリプトの LayerAt が足元 (土の道の始まり) を「土」と答えた。層の 3 つの
    # マテリアル (.rmterrain が名指す .rmmat と、その絵) が書き出しに入り、ゲームが絵つきで GPU に上げた。
    # 草木 (段階 6): .rmterrain が名指す 2 つの .rmfoliage (木: OBJ のモデル・草: 板のマテリアル。版 0.0.121 から曲がった葉の株で描く) が書き出しに入り、ゲームが
    # 両方を描き、木の幹の当たり (区画ごとに 1 つ) を物理に作った (区画の高さの格子 16 個 + 木のある区画の数)。
    # ナビ (段階 8): 地形と木の幹を焼いたナビメッシュを読み、敵 (TerrainChaser) がキャラクターまでの道を見つけた。
    if ($t[2] -eq 'terrain_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if ($gameLog -notmatch '地形「.+」を読みました') { $lacks += '地形を読んでいません' }
        $statics = [regex]::Match($gameLog, '物理: ほかのプラグインの動かない形を (\d+) 個作りました')
        if (-not $statics.Success -or [int]$statics.Groups[1].Value -le 16) { $lacks += "地形の区画の当たり (16 個) と木の幹の当たりを物理に作っていません ($($statics.Groups[1].Value) 個)" }
        if ($gameLog -notmatch '草木の種類「.+」を描きます \(木・モデル\)') { $lacks += '草木の木 (モデル) を描いていません' }
        if ($gameLog -notmatch '草木の種類「.+」を描きます \(草・葉\)') { $lacks += '草木の草 (曲がった葉の株: 版 0.0.121 からの既定) を描いていません' }
        if ($gameLog -notmatch '地形: 足元の地面の高さは .+ m です') { $lacks += 'スクリプトが地面の高さ (RMTerrain.h) を聞けていません' }
        if ($gameLog -notmatch '地形: キャラクターが地面に立ちました') { $lacks += 'キャラクターが地形に立っていません' }
        if ($gameLog -notmatch '地形: 光線が地面に当たりました') { $lacks += '光線 (rm::Physics::Raycast) が地形に当たっていません' }
        if ($gameLog -notmatch '地形: 足元の層は「土」です') { $lacks += 'スクリプトの LayerAt (RMTerrain.h) が足元の層を「土」と答えていません (焼いた地形の塗り分け SPLT)' }
        # ナビ (段階 8): 地形と木の幹を焼いたナビメッシュを読み、敵がキャラクターまでの道を見つけた。
        if ($gameLog -notmatch 'ナビ: ナビメッシュ「.+」を読みました') { $lacks += '地形のナビメッシュを読んでいません' }
        if ($gameLog -notmatch '敵: プレイヤーまでの道が見つかりました') { $lacks += '敵が地形の上でキャラクターまでの道を見つけていません' }
        $layerMaterials = ([regex]::Matches($gameLog, 'マテリアルを GPU に上げました: 7a3e5c1d9b2f4e6a8c0d1e2f3a4b5c6[123] \(絵 1\)')).Count
        if ($layerMaterials -lt 3) { $lacks += "地形の層のマテリアル 3 つ (絵つき) を読んでいません ($layerMaterials 個)" }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = "。焼いた地形 (塗り分けた 3 つの層と草木の木・草) を読んで描き、物理の当たり (区画 16 個 + 木の幹 $([int]$statics.Groups[1].Value - 16) 区画) の上にキャラクターが立ち、足元の層は「土」でした。地形のナビメッシュの上で敵がキャラクターまでの道を見つけました"
    }
    # 簡易操作の見本: テンプレートのスクリプト (簡易移動・簡易カメラ) はプラグインに一緒にコンパイルしたもの - Scripts.dll は
    # 無く (Visual Studio のビルドが要らない)、ゲームがそれを読んで走らせた: カメラが TPS でプレイヤーを追い、プレイヤーが
    # 物理のキャラクターで地面に立った (game.log)。
    if ($t[2] -eq 'easy_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch '簡易カメラ: TPS で「プレイヤー」を追います') { $lacks += '簡易カメラが動いていません' }
        if ($gameLog -notmatch '簡易移動: 「プレイヤー」が地面に立ちました') { $lacks += '簡易移動のプレイヤーが地面に立っていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (簡易移動・簡易カメラ) を Scripts.dll なしで走らせ、TPS のカメラが追い、プレイヤーが地面に立ちました'
    }
    # 小さな星の見本 (重力の場 G2): 星 (重力の場: 点) の上で、簡易移動のプレイヤーが物理のキャラクターで星の面に立ち、
    # 簡易カメラ (TPS) が追った (game.log)。
    if ($t[2] -eq 'planet_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch '簡易カメラ: TPS で「プレイヤー」を追います') { $lacks += '簡易カメラが動いていません' }
        if ($gameLog -notmatch '簡易移動: 「プレイヤー」が地面に立ちました') { $lacks += '簡易移動のプレイヤーが星に立っていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。重力の場 (点) の星の上で、簡易移動のプレイヤーが星の面に立ち、TPS のカメラが追いました'
    }
    # 簡易操作 (2D) の見本: 最初のシーン (横から) で、テンプレートのスクリプト (簡易移動 (2D 横から)・簡易カメラ (2D)) を
    # Scripts.dll なしで走らせ、カメラがプレイヤーを追い、プレイヤーが物理のキャラクター (2D) で地面に立った (game.log)。
    if ($t[2] -eq 'easy_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch '簡易カメラ \(2D\): 「プレイヤー」を追います') { $lacks += '簡易カメラ (2D) が動いていません' }
        if ($gameLog -notmatch '簡易移動 \(2D 横から\): 「プレイヤー」が地面に立ちました') { $lacks += '簡易移動 (2D 横から) のプレイヤーが地面に立っていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (簡易移動 (2D 横から)・簡易カメラ (2D)) を Scripts.dll なしで走らせ、カメラが追い、プレイヤーが地面に立ちました'
    }
    # ドット絵の見本: ゲームの設定の欄「ドットの画面」(プラグインが足すゲームの設定 "parts") が game.json に入り、2D の絵を
    # 320 x 180 の小さな絵に描いて広げた (つなぎ ドット絵 × 2D が口に答えた。game.log)。
    if ($t[2] -eq 'pixel_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        if ($gameLog -notmatch 'ドットの画面: 小さな絵 320 x 180 に描いて') {
            Write-Host "NG  $($t[2]): ドットの画面 (320 x 180) で描いていません"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。ゲームの設定の「ドットの画面」で、2D の絵を 320 x 180 に描いて広げました'
    }
    # 小さな星の見本 (2D。重力の場 G4b): 円の星 (2D の重力の場: 点) の上で、簡易移動 (2D 横から) のプレイヤーが物理のキャラクター
    # (2D) で星の面に立ち、簡易カメラ (2D) が追った (game.log)。
    if ($t[2] -eq 'planet_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch '簡易カメラ \(2D\): 「プレイヤー」を追います') { $lacks += '簡易カメラ (2D) が動いていません' }
        if ($gameLog -notmatch '簡易移動 \(2D 横から\): 「プレイヤー」が地面に立ちました') { $lacks += '簡易移動 (2D 横から) のプレイヤーが星に立っていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。2D の重力の場 (点) の円い星の上で、簡易移動 (2D 横から) のプレイヤーが星の面に立ち、簡易カメラ (2D) が追いました'
    }
    # Tween の見本: 部品「動き」が Play で始まり、0.08 秒の「ぽんと出る箱」が終わった (TweenDone)。部品「動き」で動かす
    # 「動く床」(コライダーだけ) は、動かす間だけキネマティックの剛体になった (Tween × 物理) (game.log)。
    if ($t[2] -eq 'tween_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if ($gameLog -notmatch 'Tween: 「.+」の.+の Tween が終わりました') { $lacks += 'Tween が終わっていません' }
        if ($gameLog -notmatch 'Tween: 「動く床」の剛体を、Tween で動かす間だけキネマティックにします') { $lacks += '動く床がキネマティックになっていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。部品「動き」が Play で始まって終わり (TweenDone)、動く床が動かす間だけキネマティックになりました'
    }
    # タイムラインの見本: 部品「タイムラインを流す」2 つが Play で流れ始め、0.05 秒の「ぽんと出る箱」が終わった (TimelineDone)。
    # 書き出したゲームが .rmtimeline を .rmpak から読めた (game.log)。
    if ($t[2] -eq 'timeline_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if ($gameLog -notmatch 'タイムライン: 「タイムライン」が「Opening」を流し始めました \(トラック 4 本\)') { $lacks += 'Opening が流れ始めていません' }
        if ($gameLog -notmatch 'タイムライン: 「ぽんと出る箱」の「Pop」が終わりました') { $lacks += 'Pop が終わっていません' }
        if ($gameLog -match 'タイムライン: .*(読めません|見つかりません)') { $lacks += 'タイムラインのファイルか役の物が見つかりません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。部品「タイムラインを流す」が Play で流れ始め、短いタイムラインが終わりました (TimelineDone)'
    }
    # エフェクトの見本: 部品「エフェクト」が Play で出始め、0.05 秒の「ぽんと光る」が終わった (EffectDone)。
    # 書き出したゲームが .rmeffect を .rmpak から読めた (game.log)。
    if ($t[2] -eq 'effects_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if ($gameLog -notmatch 'エフェクト: 「魔法陣」が「MagicCircle」を出し始めました \(材料 2 個\)') { $lacks += 'MagicCircle が出始めていません' }
        if ($gameLog -notmatch 'エフェクト: 「爆発」が「Explosion」を出し始めました \(材料 3 個\)') { $lacks += 'Explosion が出始めていません' }
        if ($gameLog -notmatch 'エフェクト: 「ぽんと光る」の「Pop」が終わりました') { $lacks += 'Pop が終わっていません' }
        if ($gameLog -match 'エフェクト.*(読めません|見つかりません)') { $lacks += 'エフェクトのファイルが見つかりません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。部品「エフェクト」が Play で出始め、くり返さないエフェクトが終わりました (EffectDone)'
    }
    # 乗り物の見本: 部品「乗り物」から Jolt の車 (VehicleConstraint) を作り、4 つのタイヤが床に着いた。テンプレートの
    # スクリプト「乗り物の操作」(プラグイン 乗り物 に一緒にコンパイルしたもの。Scripts.dll は無い) が車を運転し始めた (game.log)。
    # 車の音源がエンジンの音 (Assets/Sounds/engine.wav。つなぎ 乗り物 × 音 がピッチを変える) を読んで鳴らした。
    if ($t[2] -eq 'vehicle_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch '乗り物: 「車」を作りました \(車・タイヤ 4 個\)') { $lacks += '車を作っていません' }
        if ($gameLog -notmatch '乗り物: 「車」のタイヤ 4 個が地面に着きました') { $lacks += '車のタイヤが地面に着いていません' }
        if ($gameLog -notmatch '乗り物の操作: 「車」を運転します') { $lacks += '乗り物の操作が動いていません' }
        if ($gameLog -notmatch '音: 「engine\.wav」を鳴らします' -or $gameLog -match '音: .*がありません') { $lacks += 'エンジンの音 (engine.wav) を鳴らしていません' }
        if ($gameLog -match 'エンジンの音: .*がありません') { $lacks += 'エンジンの音に音源がありません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。部品「乗り物」から Jolt の車を作り、4 つのタイヤが床に着き、テンプレートのスクリプト (乗り物の操作) が Scripts.dll なしで運転し始め、エンジンの音 (engine.wav) を鳴らしました'
    }
    # デカールの見本: 置いた部品「デカール」(道の印・影の印) が床と回る台に貼られ、テンプレートのスクリプト「弾の跡を撃つ」
    # (デカール × 物理 に一緒にコンパイルしたもの。Scripts.dll は無い) が光線で当たった所に rm::Decals::Stamp で貼った (game.log)。
    if ($t[2] -eq 'decal_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'デカール: 「道の印」を [1-9]\d* 個の物に貼りました') { $lacks += '道の印を貼っていません' }
        if ($gameLog -notmatch 'デカール: 「影の印」を [1-9]\d* 個の物に貼りました') { $lacks += '影の印を貼っていません' }
        if ($gameLog -notmatch '弾の跡を撃つ: 初めに [1-9]\d* 個貼りました') { $lacks += '弾の跡を撃つが光線で当てていません' }
        if ($gameLog -notmatch 'デカール: スクリプトで貼りました \(最初の 1 つ: [1-9]\d* 個の物\)') { $lacks += 'スクリプトで貼った弾の跡を切り出していません' }
        if ($gameLog -match 'デカール(の絵|: ).*(読めません|ありません)') { $lacks += 'デカールの絵か形を読めていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。置いたデカール (道の印・影の印) を床と回る台に貼り、テンプレートのスクリプト (弾の跡を撃つ) が Scripts.dll なしで光線の当たった所に弾の跡を貼りました'
    }
    # 斬るの見本: テンプレートのスクリプト「マウスで斬る」(ゲーム制作 × 形の加工 に一緒にコンパイルしたもの。Scripts.dll は無い) が
    # 始まってすぐ、部品「斬れる」の付いた物を rm::Slice::Cut で 2 つに斬った (その場で作った形の描き手と物理も通る) (game.log)。
    if ($t[2] -eq 'slice_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'マウスで斬る: 初めに [1-9]\d* 個斬りました') { $lacks += 'マウスで斬るが初めに斬っていません' }
        if ($gameLog -match '斬る: .*(読めません|斬れません)') { $lacks += '斬れない物がありました' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (マウスで斬る) が Scripts.dll なしで、部品「斬れる」の付いた物を 2 つに斬りました'
    }
    # 道の見本: 部品「道に沿って動く」が Play で動き始め、見回りの敵が始めの点で「一周」を送り、テンプレートのスクリプト
    # (道のイベントを出す: プラグイン 道 に一緒にコンパイルしたもの。Scripts.dll は無い) が受け取った。道で動かす「動く床」
    # (コライダーだけ) は、動かす間だけキネマティックの剛体になり、「乗せる」がしっかりなので上の「乗る箱」を運んだ (道 × 物理) (game.log)。
    if ($t[2] -eq 'path_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch '道: 「.+」が道「.+」に沿って動き始めました') { $lacks += '道に沿って動き始めていません' }
        if ($gameLog -notmatch '道のイベント: 「見回りの敵」に「一周」が届きました') { $lacks += '見回りの敵に点のイベント「一周」が届いていません' }
        if ($gameLog -notmatch '道: 「動く床」の剛体を、道で動かす間だけキネマティックにします') { $lacks += '動く床がキネマティックになっていません' }
        if ($gameLog -notmatch '道: 「動く床」が「乗る箱」を乗せて運びました') { $lacks += '動く床 (しっかり) が乗る箱を運んでいません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。道に沿って動き始め、見回りの敵に点のイベント「一周」が届き (テンプレートのスクリプト)、動く床が動かす間だけキネマティックになり、上の箱をしっかり運びました'
    }
    # 関節の見本: 部品「関節」から Jolt の関節を 9 個作り (扉・振り子・ばね・台・橋の 5 つ)、重い玉が乗った橋の真ん中の関節が
    # 壊れる力を超えて外れ、見本のスクリプト (JointBreakLog。Scripts.dll) の OnEvent に OnJointBreak が届いた。台のスクリプト
    # (SliderBackAndForth) が rm::Joint でモーターを動かし始めた (game.log)。
    if ($t[2] -eq 'joints_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        $made = [regex]::Match($gameLog, '物理: 関節を (\d+) 個作りました')
        if (-not $made.Success -or [int]$made.Groups[1].Value -ne 9) { $lacks += "関節を 9 個作っていません ($($made.Groups[1].Value) 個)" }
        if ($gameLog -match '物理: 「.+」の関節 \(番号 \d+\) を作りません') { $lacks += '作れない関節があります' }
        if ($gameLog -notmatch '物理: 「橋の板 3」の関節 \(番号 0\) が外れました') { $lacks += '橋の真ん中の関節が外れていません' }
        if ($gameLog -notmatch '関節の見本: 「橋の板 3」の関節 \(番号 0\) が壊れました') { $lacks += 'スクリプトに OnJointBreak が届いていません' }
        if ($gameLog -notmatch '関節の見本: 台をモーターで上下させます') { $lacks += '台のスクリプトが動いていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。関節を 9 個作り、重い玉で橋の真ん中の関節が外れて、スクリプトに OnJointBreak が届きました'
    }
    # 会話の見本 (docs/LANGUAGE_DIALOG.md): ゲームの設定の文字の表 (Texts.rmtext・4 行) を読んで言語を選び、見本のスクリプト (TalkStarter。
    # Scripts.dll) がシーンのスクリプトの欄 (rm::DialogRef) の会話 (Hello.rmdialog・16 行) を始め、LanguageButton が rm::Lang で今の言語を聞けた (game.log)。
    if ($t[2] -eq 'dialog_sample') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if ($gameLog -notmatch 'ゲームの言語: (ja|en) \(文字の表 4 行\)') { $lacks += '文字の表 (4 行) を読んで言語を選んでいません' }
        if ($gameLog -notmatch '会話「Hello」を始めました \(16 行\)') { $lacks += '会話 (Hello.rmdialog・16 行) を読んで始めていません' }
        if ($gameLog -notmatch '会話の見本: 会話を始めました') { $lacks += 'スクリプトの rm::Dialog::Start が成功していません' }
        if ($gameLog -notmatch '会話の見本: 今の言語は (ja|en)') { $lacks += 'スクリプトの rm::Lang::Current が言語を返していません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。文字の表を読んで言語を選び、スクリプトが会話を始めました'
    }
    # デバッグコンソールの見本 (docs/DEBUG_CONSOLE.md): 書き出しの「デバッグコンソールを入れる」がオンなので、プラグインがゲームに入り、
    # 見本のスクリプト (ConsoleSample。Scripts.dll) が rm::Console::Add でコマンドを足し、rm::Console::Run で動かせた (game.log)。
    if ($t[2] -eq 'console_sample') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if ($gameLog -notmatch 'プラグイン: rm_engine / debug_console') { $lacks += 'デバッグコンソールのプラグインがゲームに入っていません' }
        if ($gameLog -notmatch 'コンソールの見本: コマンド hello を足しました') { $lacks += 'スクリプトの rm::Console::Add が成功していません' }
        if ($gameLog -notmatch 'コンソールの見本: hello を 1 回動かしました \(テスト\)') { $lacks += 'rm::Console::Run でコマンドが動いていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。デバッグコンソールが入り、スクリプトがコマンドを足して動かしました'
    }
    # 実績の見本 (docs/ACHIEVEMENTS.md): ゲームの設定の「実績の一覧」が書き出しに入り、プラグイン 実績 がゲームに入った。
    # 1 回目: 見本のスクリプト (AchievementSample。Scripts.dll) が rm::Achievements::Unlock で「first_clear」を取り、
    # この PC の Saves に achievements.json を書いた。2 回目: その記録を読み、取ってあるので隠し実績「secret_room」を取った (game.log)。
    if ($t[2] -eq 'achievements_sample') {
        $utf8 = New-Object System.Text.UTF8Encoding $false
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $lacks = @()
        if ($gameLog -notmatch 'プラグイン: rm_engine / achievements') { $lacks += '実績のプラグインがゲームに入っていません' }
        if ($gameLog -notmatch '実績の見本: まだ何も取っていません') { $lacks += '1 回目が記録の無い所から始まっていません' }
        if ($gameLog -notmatch '実績を取りました: first_clear') { $lacks += 'スクリプトの rm::Achievements::Unlock で first_clear を取っていません' }
        if (-not (Test-Path $achievementsFile)) { $lacks += "記録 ($achievementsFile) を書いていません" }
        if ($lacks.Count -eq 0) {
            $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
            $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
            if ($r.ExitCode -ne 0) { $lacks += "2 回目の --smoke が失敗しました (終了コード $($r.ExitCode))" }
            if ($gameLog -notmatch '実績の見本: 前の記録を読みました') { $lacks += '2 回目に前の記録を読んでいません' }
            if ($gameLog -notmatch '実績を取りました: secret_room') { $lacks += '2 回目に隠し実績 secret_room を取っていません' }
            $saved = if (Test-Path $achievementsFile) { [IO.File]::ReadAllText($achievementsFile, $utf8) } else { '' }
            if (-not ($saved.Contains('first_clear') -and $saved.Contains('secret_room'))) { $lacks += '記録に first_clear と secret_room がありません' }
        }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        if (Test-Path $achievementsFile) { Remove-Item -Force $achievementsFile }  # (この PC に検査の記録を残さない)
        $sound = '。スクリプトが実績 first_clear を取ってこの PC に記録し、2 回目の起動でそれを読んで隠し実績 secret_room を取りました'
    }
    # 書き出しの「デバッグコンソールを入れる」がオフ (既定) のゲームには、コンソールのコードが入らない (配るゲームでコマンドを打てない)。
    if ($t[2] -eq 'game') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        if ($gameLog -match 'プラグイン: rm_engine / debug_console') {
            Write-Host "NG  $($t[2]): 「デバッグコンソールを入れる」がオフなのに、デバッグコンソールがゲームに入っています"
            $failed++
            continue
        }
    }
    # 2D のパーティクルの見本 (docs/ANIMATION_PARTICLES.md 3-5): 煙・炎・火花の 3 つを、2D の絵のスプライトの間に描いた (game.log)。
    if ($t[2] -eq 'particles_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $drawn = @([regex]::Matches($gameLog, '2D のパーティクル: エンティティ \d+ をスプライトの間に描きました')).Count
        if ($drawn -lt 3) {
            Write-Host "NG  $($t[2]): 2D のパーティクルを $drawn 個しか描いていません (3 個のはず)"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = "。2D のパーティクル $drawn 個をスプライトの間に描きました"
    }
    # ジャンルの見本 STG (ROADMAP 作る順 35): テンプレートのスクリプト (ジャンル: STG に一緒にコンパイルしたもの。Scripts.dll は
    # 無い) が面を始め、最初の波の敵を Prefab から出し、自機が動き出した (game.log)。
    if ($t[2] -eq 'stg_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch 'STG: 面を始めました \(波 10 個') { $lacks += 'STG のゲームが始まっていません' }
        if ($gameLog -notmatch 'STG: 波 1 を出しました \(敵 5 体\)') { $lacks += '最初の波の敵を Prefab から出していません' }
        if ($gameLog -notmatch 'STG の自機: 「自機」') { $lacks += 'STG の自機が動いていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (STG のゲーム・自機・敵) を Scripts.dll なしで走らせ、面を始めて最初の波の敵を Prefab から出しました'
    }
    # ジャンルの見本 パズル (箱押し): テンプレートのスクリプト (ジャンル: パズル) が面を文字から読み、壁・箱・自分を Prefab で並べた (game.log)。
    if ($t[2] -eq 'puzzle_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch '箱押し: 面 1「はじめの一歩」を始めました \(箱 1 個\)') { $lacks += '箱押しの面を並べていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (箱押しの盤) を Scripts.dll なしで走らせ、1 面を Prefab で並べました'
    }
    # ジャンルの見本 横アクション: テンプレートのスクリプト (ジャンル: 横アクション) が面を始め、自分が地面に立った (game.log)。
    if ($t[2] -eq 'action_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch '横アクション: 面を始めました \(残機 3・敵 \d+ 体・コイン \d+ 枚\)') { $lacks += '横アクションのゲームが始まっていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (横アクションのゲーム・敵・拾う物) を Scripts.dll なしで走らせ、面を始めました'
    }
    # ジャンルの見本 RPG: テンプレートのスクリプト (ジャンル: RPG) が始め、主人公の強さを出した (game.log)。
    if ($t[2] -eq 'rpg_2d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch 'RPG: 始めました \(ゆうしゃ レベル 1・体力 30/30・20 G・薬 1\)') { $lacks += 'RPG のゲームが始まっていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (RPG のゲーム・主人公・町の人) を Scripts.dll なしで走らせ、始めました'
    }
    # ジャンルの見本 レース: テンプレートのスクリプト (ジャンル: レース) が車とチェックポイントを数えて始めた (game.log)。
    if ($t[2] -eq 'race_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch 'レース: 始めました \(車 4 台・3 周・チェックポイント 16 個\)') { $lacks += 'レースのゲームが始まっていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (レースのゲーム・レースの車) を Scripts.dll なしで走らせ、車 4 台で始めました'
    }
    # ジャンルの見本 3D アクション: テンプレートのスクリプト (ジャンル: 3D アクション) が雑魚を数えて始めた (game.log)。
    if ($t[2] -eq 'action_3d') {
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), (New-Object System.Text.UTF8Encoding $false))
        $lacks = @()
        if (Test-Path (Join-Path $game 'Scripts.dll')) { $lacks += 'Scripts.dll が入っています (テンプレートのスクリプトだけのはず)' }
        if ($gameLog -notmatch 'スクリプト: テンプレートのスクリプト \d+ 個') { $lacks += 'テンプレートのスクリプトを読んでいません' }
        if ($gameLog -notmatch '3D アクション: 始めました \(体力 5・雑魚 6 体\)') { $lacks += '3D アクションのゲームが始まっていません' }
        if ($lacks.Count -gt 0) {
            Write-Host "NG  $($t[2]): $($lacks -join '・')"
            Get-Content (Join-Path $game 'game.log') -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
            continue
        }
        $sound = '。テンプレートのスクリプト (3D アクションのゲーム・敵・ボス) を Scripts.dll なしで走らせ、始めました'
    }
    $size = [Math]::Round($exe[0].Length / 1KB)
    $pak = [Math]::Round((Get-Item (Join-Path $game 'Game.rmpak')).Length / 1KB, 1)
    Write-Host "OK  $($t[2]): $($exe[0].Name) ($size KB)・Game.rmpak ($pak KB) を書き出し、--smoke で起動して閉じました$sound"
}
# (ここから組 3 と 4: 作ったプロジェクトに手を入れてから書き出す検査)
if (In-Part 3) {
# スクリプトつきのゲーム: テンプレート 「ゲーム」 (見本のスクリプト ArrowMover) で、それをつけた
# エンティティをシーンに置き、スクリプトを作って、プロジェクトを書き出し、ゲームを --smoke で動かす:
# game.log にそのスクリプトの BeginPlay と、動いたフレーム数つきの EndPlay が出なければならない
# (Scripts.dll を読んで走らせた)。
$dir = Join-Path $work 'game_scripts'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_scripts: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $guid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $dir 'Project\Assets\Scenes'
    New-Item -ItemType Directory -Force $scenes | Out-Null
    $scene = '{"kind": "rm_engine.scene", "format": 1, "nextId": 2, "entities": [{"id": 1, "parent": 0, "name": "Player", "active": true, "components": [' +
             '{"type": "rm::space3d::Transform", "data": {}}, {"type": "ArrowMover", "data": {"speed": 3}}]}]}'
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene'), $scene, $utf8)
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene.meta'), "{`"guid`": `"$guid`", `"name`": `"Main.rmscene`"}", $utf8)
    $doc = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $entry = [ordered]@{ author = 'rm_engine'; plugin = 'game_production'; software = 'game';
                         data = [ordered]@{ settings = @{ space = '3d' }; sceneList = [ordered]@{ scenes = @($guid); open = $guid } } }
    $doc | Add-Member -NotePropertyName softwareData -NotePropertyValue @($entry) -Force
    [IO.File]::WriteAllText($rmpf, ($doc | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_scripts: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } elseif (-not (Test-Path (Join-Path $game 'Scripts.dll'))) {
        Write-Host 'NG  game_scripts: Scripts.dll が書き出しに入っていません'
        $failed++
    } elseif (($leak = Find-PcPath (Join-Path $game 'Scripts.dll') $dir) -or ($leak = Find-PcPath $exe[0].FullName $dir)) {
        # (スクリプトは書き出し用に作る: Release、デバッグ情報なし - DLL に .pdb のパスを入れない)
        Write-Host "NG  game_scripts: Scripts.dll か exe にこの PC のパスが残っています: $leak"
        $failed++
    } elseif (@(Get-ChildItem $game -Filter *.pdb).Count -gt 0) {
        Write-Host 'NG  game_scripts: .pdb が入っています'
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $ticked = [regex]::Match($gameLog, '「Player」: (\d+) コマ動きました')
        if ($r.ExitCode -ne 0 -or -not $gameLog.Contains('「Player」を矢印キー・WASD・ゲームパッドで動かせます') -or -not $ticked.Success -or [int]$ticked.Groups[1].Value -lt 1) {
            Write-Host "NG  game_scripts: スクリプトが回っていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            $size = [Math]::Round($exe[0].Length / 1KB)
            Write-Host "OK  game_scripts: $($exe[0].Name) ($size KB) + Scripts.dll を書き出し、--smoke で BeginPlay と Tick ($($ticked.Groups[1].Value) コマ) が回りました"
        }
    }
}

# 世界のセーブ (docs/SAVE.md): テンプレート 「ゲーム」 に、「セーブする」と見本のスクリプト WorldCheck を付けた
# Player を置いて書き出す。WorldCheck は最初の Tick で Player を x = 5 に置いて rm::Save::WriteWorld、x = -1 に
# 動かしてから ReadWorld。フレームの後でシーンが読み直されて x = 5 に戻り、BeginPlay がそれを game.log に書く
# (本物のスクリプトの DLL・%LOCALAPPDATA%\<exe>\Saves のファイル・書き出したゲームの切り替え)。
$dir = Join-Path $work 'game_world_save'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_world_save: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $scripts = Join-Path $dir 'Project\Assets\Scripts'
    $header = "#pragma once`n#include `"RM.h`"`n`nRM_SCRIPT(Label=`"WorldCheck`")`nstruct WorldCheck {`n    RM_TRANSIENT() int frames = 0;`n" +
              "    void BeginPlay(rm::Entity self);`n    void Tick(rm::Entity self, float dt);`n};`n"
    $source = "#include `"WorldCheck.h`"`n#include `"RM3D.h`"`n#include <string>`n`nnamespace {`nbool g_asked = false;`n}`n`n" +
              "void WorldCheck::BeginPlay(rm::Entity self) {`n    rm::Log::Info(`"WorldCheck: x = `" + std::to_string(static_cast<int>(rm::Transform3D(self).Position().x)));`n}`n`n" +
              "void WorldCheck::Tick(rm::Entity self, float) {`n    if (g_asked) return;`n    g_asked = true;`n    rm::Transform3D t(self);`n" +
              "    t.SetPosition(rm::Vec3{5, 0, 0});`n    const bool wrote = rm::Save::WriteWorld(`"check`");`n    t.SetPosition(rm::Vec3{-1, 0, 0});`n" +
              "    const bool read = rm::Save::ReadWorld(`"check`");`n    rm::Log::Info(std::string(`"WorldCheck: wrote `") + (wrote ? `"1`" : `"0`") + `" read `" + (read ? `"1`" : `"0`"));`n}`n"
    [IO.File]::WriteAllText((Join-Path $scripts 'WorldCheck.h'), $header, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'WorldCheck.cpp'), $source, $utf8)
    $guid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $dir 'Project\Assets\Scenes'
    New-Item -ItemType Directory -Force $scenes | Out-Null
    $scene = '{"kind": "rm_engine.scene", "format": 2, "nextId": 2, "entities": [{"id": 1, "parent": 0, "name": "Player", "active": true, "components": [' +
             '{"type": "rm::space3d::Transform", "data": {}}, {"type": "rm::game_production::Saveable", "data": {}}, {"type": "WorldCheck", "data": {}}]}]}'
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene'), $scene, $utf8)
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene.meta'), "{`"guid`": `"$guid`", `"name`": `"Main.rmscene`"}", $utf8)
    $doc = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $entry = [ordered]@{ author = 'rm_engine'; plugin = 'game_production'; software = 'game';
                         data = [ordered]@{ settings = @{ space = '3d' }; sceneList = [ordered]@{ scenes = @($guid); open = $guid } } }
    $doc | Add-Member -NotePropertyName softwareData -NotePropertyValue @($entry) -Force
    [IO.File]::WriteAllText($rmpf, ($doc | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1 -or -not (Test-Path (Join-Path $game 'Scripts.dll'))) {
        Write-Host "NG  game_world_save: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        # (このゲームのセーブの置き場所。前の検査の残りを消してから走らせ、終わったら消す)
        $save = Join-Path $env:LOCALAPPDATA "$($exe[0].BaseName)\Saves\save_check.json"
        Remove-Item $save -ErrorAction SilentlyContinue
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $wroteWorld = (Test-Path $save) -and ([IO.File]::ReadAllText($save, $utf8) -match '"world"')
        Remove-Item $save -ErrorAction SilentlyContinue
        $ok = $r.ExitCode -eq 0 -and $wroteWorld -and $gameLog.Contains('WorldCheck: x = 0') -and $gameLog.Contains('WorldCheck: wrote 1 read 1') -and
              $gameLog.Contains('セーブした世界を読みました: 値を戻した物 1 個') -and $gameLog.Contains('WorldCheck: x = 5')
        if (-not $ok) {
            Write-Host "NG  game_world_save: 世界のセーブで場所が戻っていません (終了コード $($r.ExitCode)・セーブのファイル $wroteWorld)"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_world_save: WriteWorld でセーブのファイルに世界を書き、ReadWorld でシーンを読み直して Player が x = 5 に戻りました"
        }
    }
}

# ヒットストップ (docs/NEXT_DESIGN.md 19-1): テンプレート 「ゲーム」 に、見本のスクリプト HitStopCheck と「回り続ける」を付けた Player と、
# 「回り続ける」だけの Other を置いて書き出す。HitStopCheck は BeginPlay で rm::HitStop(self, 10 秒, 震え) を頼み、Tick で dt が 0
# (止めている) のコマを数え、EndPlay で自分と Other の回った角度を game.log に書く: 止めた Player は回らず、Other は回る
# (本物のスクリプトの DLL・時間の部分の版 2・書き出したゲームのシステムと震え)。
$dir = Join-Path $work 'game_hitstop'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_hitstop: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $scripts = Join-Path $dir 'Project\Assets\Scripts'
    $header = "#pragma once`n#include `"RM.h`"`n`nRM_SCRIPT(Label=`"HitStopCheck`")`nstruct HitStopCheck {`n    RM_TRANSIENT() int frames = 0;`n" +
              "    RM_TRANSIENT() int stopped = 0;`n    void BeginPlay(rm::Entity self);`n    void Tick(rm::Entity self, float dt);`n" +
              "    void EndPlay(rm::Entity self);`n};`n"
    $source = "#include `"HitStopCheck.h`"`n#include `"RM3D.h`"`n#include <string>`n`n" +
              "void HitStopCheck::BeginPlay(rm::Entity self) { rm::HitStop(self, 10.0f, {0.05f, 0.0f}); }`n`n" +
              "void HitStopCheck::Tick(rm::Entity self, float dt) {`n    ++frames;`n    if (dt == 0.0f && rm::HitStopLeft(self) > 0.0f) ++stopped;`n}`n`n" +
              "void HitStopCheck::EndPlay(rm::Entity self) {`n    const int mine = static_cast<int>(rm::Transform3D(self).Rotation().y);`n" +
              "    const int other = static_cast<int>(rm::Transform3D(rm::Find(`"Other`")).Rotation().y);`n" +
              "    rm::Log::Info(`"HitStopCheck: stopped `" + std::to_string(stopped) + `"/`" + std::to_string(frames) + `" spin `" + std::to_string(mine) +`n" +
              "                  `" other `" + std::to_string(other));`n}`n"
    [IO.File]::WriteAllText((Join-Path $scripts 'HitStopCheck.h'), $header, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'HitStopCheck.cpp'), $source, $utf8)
    $guid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $dir 'Project\Assets\Scenes'
    New-Item -ItemType Directory -Force $scenes | Out-Null
    $spin = '{"type": "rm::game_x_3d::Spin", "data": {"degreesPerSecond": [0, 90, 0]}}'
    $scene = '{"kind": "rm_engine.scene", "format": 2, "nextId": 3, "entities": [{"id": 1, "parent": 0, "name": "Player", "active": true, "components": [' +
             '{"type": "rm::space3d::Transform", "data": {}}, ' + $spin + ', {"type": "HitStopCheck", "data": {}}]}, ' +
             '{"id": 2, "parent": 0, "name": "Other", "active": true, "components": [{"type": "rm::space3d::Transform", "data": {}}, ' + $spin + ']}]}'
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene'), $scene, $utf8)
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene.meta'), "{`"guid`": `"$guid`", `"name`": `"Main.rmscene`"}", $utf8)
    $doc = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $entry = [ordered]@{ author = 'rm_engine'; plugin = 'game_production'; software = 'game';
                         data = [ordered]@{ settings = @{ space = '3d' }; sceneList = [ordered]@{ scenes = @($guid); open = $guid } } }
    $doc | Add-Member -NotePropertyName softwareData -NotePropertyValue @($entry) -Force
    [IO.File]::WriteAllText($rmpf, ($doc | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1 -or -not (Test-Path (Join-Path $game 'Scripts.dll'))) {
        Write-Host "NG  game_hitstop: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $m = [regex]::Match($gameLog, 'HitStopCheck: stopped (\d+)/(\d+) spin (-?\d+) other (-?\d+)')
        $ok = $r.ExitCode -eq 0 -and $m.Success -and [int]$m.Groups[2].Value -ge 1 -and $m.Groups[1].Value -eq $m.Groups[2].Value -and
              [int]$m.Groups[3].Value -eq 0 -and [int]$m.Groups[4].Value -ge 1
        if (-not $ok) {
            Write-Host "NG  game_hitstop: 止めた物が止まっていないか、ほかの物まで止まっています (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_hitstop: rm::HitStop で止めた Player は $($m.Groups[2].Value) コマとも dt 0 で回らず、止めていない Other は $($m.Groups[4].Value) 度回りました"
        }
    }
}

# チェックポイント (docs/NEXT_DESIGN.md 19-2): テンプレート 「ゲーム」 に、タグ Player と見本のスクリプト CheckpointCheck を付けた Player と、
# 部品「チェックポイント」を付けた Flag (x = 3、Y に 60 度回す) を置いて書き出す。CheckpointCheck は最初の Tick で Flag の所へ動き、
# 通った知らせ (CheckpointReached) を受けると遠くへ動いてから rm::Checkpoint::Respawn(self) を呼び、Respawned を受けたときの位置と
# 向きを EndPlay で game.log に書く (本物のスクリプトの DLL・サービス・イベント・書き出したゲームの PlaceInfo)。
$dir = Join-Path $work 'game_checkpoint'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_checkpoint: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $scripts = Join-Path $dir 'Project\Assets\Scripts'
    $header = "#pragma once`n#include `"RM.h`"`n`nRM_SCRIPT(Label=`"CheckpointCheck`")`nstruct CheckpointCheck {`n    RM_TRANSIENT() int frames = 0;`n" +
              "    RM_TRANSIENT() int reached = 0;`n    RM_TRANSIENT() int respawned = 0;`n    RM_TRANSIENT() float x = -1;`n    RM_TRANSIENT() float turn = -1;`n" +
              "    void Tick(rm::Entity self, float dt);`n    void OnEvent(rm::Entity self, const rm::Event& e);`n    void EndPlay(rm::Entity self);`n};`n"
    $source = "#include `"CheckpointCheck.h`"`n#include `"RM3D.h`"`n#include <cmath>`n#include <string>`n`n" +
              "void CheckpointCheck::Tick(rm::Entity self, float) {`n    if (frames++ == 0) rm::Transform3D(self).SetPosition({3, 0, 0});`n}`n`n" +
              "void CheckpointCheck::OnEvent(rm::Entity self, const rm::Event& e) {`n" +
              "    if (e.Is(`"CheckpointReached`")) {`n        ++reached;`n        rm::Transform3D(self).SetPosition({40, 0, 0});`n" +
              "        if (!rm::Checkpoint::Respawn(self)) rm::Log::Warn(`"CheckpointCheck: Respawn failed`");`n    }`n" +
              "    if (e.Is(`"Respawned`")) {`n        ++respawned;`n        x = rm::Transform3D(self).Position().x;`n        turn = rm::Transform3D(self).Rotation().y;`n    }`n}`n`n" +
              "void CheckpointCheck::EndPlay(rm::Entity) {`n" +
              "    rm::Log::Info(`"CheckpointCheck: reached `" + std::to_string(reached) + `" respawned `" + std::to_string(respawned) +`n" +
              "                  `" x `" + std::to_string(std::lround(x * 10)) + `" turn `" + std::to_string(std::lround(turn)) +`n" +
              "                  `" has `" + std::to_string(rm::Checkpoint::Reached() ? 1 : 0));`n}`n"
    [IO.File]::WriteAllText((Join-Path $scripts 'CheckpointCheck.h'), $header, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'CheckpointCheck.cpp'), $source, $utf8)
    $guid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $dir 'Project\Assets\Scenes'
    New-Item -ItemType Directory -Force $scenes | Out-Null
    $scene = '{"kind": "rm_engine.scene", "format": 2, "nextId": 3, "entities": [{"id": 1, "parent": 0, "name": "Player", "tag": "Player", "active": true, "components": [' +
             '{"type": "rm::space3d::Transform", "data": {}}, {"type": "CheckpointCheck", "data": {}}]}, ' +
             '{"id": 2, "parent": 0, "name": "Flag", "active": true, "components": [{"type": "rm::space3d::Transform", "data": {"position": [3, 0, 0], "rotation": [0, 60, 0]}}, ' +
             '{"type": "rm::game_production::Checkpoint", "data": {}}]}]}'
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene'), $scene, $utf8)
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene.meta'), "{`"guid`": `"$guid`", `"name`": `"Main.rmscene`"}", $utf8)
    $doc = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $entry = [ordered]@{ author = 'rm_engine'; plugin = 'game_production'; software = 'game';
                         data = [ordered]@{ settings = @{ space = '3d' }; sceneList = [ordered]@{ scenes = @($guid); open = $guid } } }
    $doc | Add-Member -NotePropertyName softwareData -NotePropertyValue @($entry) -Force
    [IO.File]::WriteAllText($rmpf, ($doc | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1 -or -not (Test-Path (Join-Path $game 'Scripts.dll'))) {
        Write-Host "NG  game_checkpoint: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $m = [regex]::Match($gameLog, 'CheckpointCheck: reached (\d+) respawned (\d+) x (-?\d+) turn (-?\d+) has (\d)')
        $ok = $r.ExitCode -eq 0 -and $m.Success -and $m.Groups[1].Value -eq '1' -and $m.Groups[2].Value -eq '1' -and
              $m.Groups[3].Value -eq '30' -and $m.Groups[4].Value -eq '60' -and $m.Groups[5].Value -eq '1'
        if (-not $ok) {
            Write-Host "NG  game_checkpoint: チェックポイントを通らないか、戻す所が違います (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_checkpoint: Player が Flag を 1 回通って戻る場所にし、遠くから rm::Checkpoint::Respawn で x = 3・Y 60 度 (Flag の向き) に戻りました"
        }
    }
}

# フォトモード (docs/NEXT_DESIGN.md 19-3): テンプレート 「ゲーム」 に、カメラ (3D) と見本のスクリプト PhotoCheck を付けた Camera を置き、
# ゲームの設定で「フォトモード」を使うにして書き出す。PhotoCheck は最初の Tick で rm::Photo::Enter・寄る 2 倍・Take・UI を隠すを呼び、
# 入った後の dt が 0 (時間が止まる) のフレームと、PhotoTaken で届いたファイルを EndPlay で game.log に書く (本物のスクリプトの DLL・
# サービス・書き出したゲームの描く所から写して PNG に書く)。写真はピクチャ\<ゲームの名前> に書かれるので、確かめた後で消す。
$dir = Join-Path $work 'game_photo'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_photo: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $scripts = Join-Path $dir 'Project\Assets\Scripts'
    $header = "#pragma once`n#include `"RM.h`"`n#include <string>`n`nRM_SCRIPT(Label=`"PhotoCheck`")`nstruct PhotoCheck {`n    RM_TRANSIENT() int frames = 0;`n" +
              "    RM_TRANSIENT() int entered = 0;`n    RM_TRANSIENT() int events = 0;`n    RM_TRANSIENT() int taken = 0;`n    RM_TRANSIENT() int frozen = 0;`n" +
              "    RM_TRANSIENT() std::string file;`n" +
              "    void Tick(rm::Entity self, float dt);`n    void OnEvent(rm::Entity self, const rm::Event& e);`n    void EndPlay(rm::Entity self);`n};`n"
    $source = "#include `"PhotoCheck.h`"`n`n" +
              "void PhotoCheck::Tick(rm::Entity, float dt) {`n    if (frames++ == 0) {`n        entered = rm::Photo::Enter() ? 1 : 0;`n" +
              "        rm::Photo::Set(rm::PhotoValue::Zoom, 2);`n        if (!rm::Photo::Take()) rm::Log::Warn(`"PhotoCheck: Take failed`");`n" +
              "        rm::Photo::SetUiHidden(true);`n    } else if (dt == 0) {`n        ++frozen;`n    }`n}`n`n" +
              "void PhotoCheck::OnEvent(rm::Entity, const rm::Event& e) {`n    if (e.Is(`"PhotoModeEntered`")) ++events;`n" +
              "    if (e.Is(`"PhotoTaken`")) {`n        ++taken;`n        file = std::string(e.text);`n    }`n}`n`n" +
              "void PhotoCheck::EndPlay(rm::Entity) {`n" +
              "    rm::Log::Info(`"PhotoCheck: entered `" + std::to_string(entered) + `" events `" + std::to_string(events) + `" taken `" + std::to_string(taken) +`n" +
              "                  `" frozen `" + std::to_string(frozen) + `" active `" + std::to_string(rm::Photo::Active() ? 1 : 0) + `" file `" + file + `"|`");`n}`n"
    [IO.File]::WriteAllText((Join-Path $scripts 'PhotoCheck.h'), $header, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'PhotoCheck.cpp'), $source, $utf8)
    $guid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $dir 'Project\Assets\Scenes'
    New-Item -ItemType Directory -Force $scenes | Out-Null
    $scene = '{"kind": "rm_engine.scene", "format": 2, "nextId": 3, "entities": [{"id": 1, "parent": 0, "name": "Camera", "active": true, "components": [' +
             '{"type": "rm::space3d::Transform", "data": {"position": [0, 1, -5]}}, {"type": "rm::game_x_3d::Camera", "data": {}}, {"type": "PhotoCheck", "data": {}}]}, ' +
             '{"id": 2, "parent": 0, "name": "Box", "active": true, "components": [{"type": "rm::space3d::Transform", "data": {}}]}]}'
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene'), $scene, $utf8)
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene.meta'), "{`"guid`": `"$guid`", `"name`": `"Main.rmscene`"}", $utf8)
    $doc = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $entry = [ordered]@{ author = 'rm_engine'; plugin = 'game_production'; software = 'game';
                         data = [ordered]@{ settings = [ordered]@{ space = '3d'; photoMode = @{ enabled = $true } }; sceneList = [ordered]@{ scenes = @($guid); open = $guid } } }
    $doc | Add-Member -NotePropertyName softwareData -NotePropertyValue @($entry) -Force
    [IO.File]::WriteAllText($rmpf, ($doc | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1 -or -not (Test-Path (Join-Path $game 'Scripts.dll'))) {
        Write-Host "NG  game_photo: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $photoDir = Join-Path ([Environment]::GetFolderPath('MyPictures')) $exe[0].BaseName
        $hadDir = Test-Path $photoDir
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $m = [regex]::Match($gameLog, 'PhotoCheck: entered (\d+) events (\d+) taken (\d+) frozen (\d+) active (\d) file ([^|]*)\|')
        $file = if ($m.Success) { $m.Groups[6].Value } else { '' }
        $png = $false
        if ($file -ne '' -and (Test-Path -LiteralPath $file)) {
            $bytes = [IO.File]::ReadAllBytes($file)
            $png = $bytes.Length -gt 24 -and $bytes[0] -eq 0x89 -and $bytes[1] -eq 0x50 -and $bytes[2] -eq 0x4E -and $bytes[3] -eq 0x47
            $inPictures = [IO.Path]::GetDirectoryName($file) -eq $photoDir
            Remove-Item -LiteralPath $file -Force
            if (-not $hadDir -and (Test-Path $photoDir) -and @(Get-ChildItem $photoDir -Force).Count -eq 0) { Remove-Item $photoDir -Force }
            $png = $png -and $inPictures
        }
        $ok = $r.ExitCode -eq 0 -and $m.Success -and $m.Groups[1].Value -eq '1' -and $m.Groups[2].Value -eq '1' -and $m.Groups[3].Value -eq '1' -and
              [int]$m.Groups[4].Value -ge 1 -and $m.Groups[5].Value -eq '1' -and $png
        if (-not $ok) {
            Write-Host "NG  game_photo: フォトモードに入れないか、写真を撮れません (終了コード $($r.ExitCode)・PNG $png)"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_photo: rm::Photo::Enter で時間が止まり ($($m.Groups[4].Value) フレーム dt 0)、Take でピクチャ\$($exe[0].BaseName) に PNG を書きました (確かめた後で消しました)"
        }
    }
}

# データのアセット (docs/NEXT_DESIGN.md 19-4): テンプレート 「ゲーム」 に、スクリプトの RM_STRUCT Item と、rm::DataRef<Item> の欄を持つ
# 見本のスクリプト DataCheck を書き、Assets/Data に Sword.rmdata (DataCheck の欄が名指す) と Shield.rmdata (どこからも名指されない) を
# 置いて書き出す。DataCheck は BeginPlay で DataRef::Get・rm::Data::All・Find("Shield")・NameOf を game.log に書く (本物のスクリプトの
# DLL の RmDataTypes・名指されないデータも書き出しに入る・書き出したゲームの読み取り)。
$dir = Join-Path $work 'game_data'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_data: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $scripts = Join-Path $dir 'Project\Assets\Scripts'
    $header = "#pragma once`n#include `"RM.h`"`n#include <string>`n`nRM_STRUCT(Label=`"Item`")`nstruct Item {`n    RM_PROPERTY(Edit) int price = 1;`n" +
              "    RM_PROPERTY(Edit) std::string title;`n};`n`nRM_SCRIPT(Label=`"DataCheck`")`nstruct DataCheck {`n    RM_PROPERTY(Edit) rm::DataRef<Item> item;`n" +
              "    void BeginPlay(rm::Entity self);`n};`n"
    $source = "#include `"DataCheck.h`"`n`n" +
              "void DataCheck::BeginPlay(rm::Entity) {`n    const Item* a = item.Get();`n    const Item* s = rm::Data::Find<Item>(`"Shield`");`n" +
              "    rm::Log::Info(`"DataCheck: get `" + std::to_string(a ? a->price : -1) + `" title `" + (a ? a->title : std::string(`"-`")) +`n" +
              "                  `" all `" + std::to_string(rm::Data::All<Item>().size()) + `" shield `" + std::to_string(s ? s->price : -1) +`n" +
              "                  `" name `" + rm::Data::NameOf(a));`n}`n"
    [IO.File]::WriteAllText((Join-Path $scripts 'DataCheck.h'), $header, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'DataCheck.cpp'), $source, $utf8)
    $data = Join-Path $dir 'Project\Assets\Data'
    New-Item -ItemType Directory -Force $data | Out-Null
    $sword = [Guid]::NewGuid().ToString('N')
    $shield = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $data 'Sword.rmdata'), '{"kind": "rm_engine.data", "format": 1, "type": "Item", "data": {"price": 120, "title": "Sword"}}', $utf8)
    [IO.File]::WriteAllText((Join-Path $data 'Sword.rmdata.meta'), "{`"guid`": `"$sword`", `"name`": `"Sword.rmdata`"}", $utf8)
    [IO.File]::WriteAllText((Join-Path $data 'Shield.rmdata'), '{"kind": "rm_engine.data", "format": 1, "type": "Item", "data": {"price": 80}}', $utf8)
    [IO.File]::WriteAllText((Join-Path $data 'Shield.rmdata.meta'), "{`"guid`": `"$shield`", `"name`": `"Shield.rmdata`"}", $utf8)
    $guid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $dir 'Project\Assets\Scenes'
    New-Item -ItemType Directory -Force $scenes | Out-Null
    $scene = '{"kind": "rm_engine.scene", "format": 2, "nextId": 2, "entities": [{"id": 1, "parent": 0, "name": "Shop", "active": true, "components": [' +
             '{"type": "rm::space3d::Transform", "data": {}}, {"type": "DataCheck", "data": {"item": "' + $sword + '"}}]}]}'
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene'), $scene, $utf8)
    [IO.File]::WriteAllText((Join-Path $scenes 'Main.rmscene.meta'), "{`"guid`": `"$guid`", `"name`": `"Main.rmscene`"}", $utf8)
    $doc = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $entry = [ordered]@{ author = 'rm_engine'; plugin = 'game_production'; software = 'game';
                         data = [ordered]@{ settings = @{ space = '3d' }; sceneList = [ordered]@{ scenes = @($guid); open = $guid } } }
    $doc | Add-Member -NotePropertyName softwareData -NotePropertyValue @($entry) -Force
    [IO.File]::WriteAllText($rmpf, ($doc | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1 -or -not (Test-Path (Join-Path $game 'Scripts.dll'))) {
        Write-Host "NG  game_data: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $m = [regex]::Match($gameLog, 'DataCheck: get (-?\d+) title (\S+) all (\d+) shield (-?\d+) name (\S*)')
        $ok = $r.ExitCode -eq 0 -and $m.Success -and $m.Groups[1].Value -eq '120' -and $m.Groups[2].Value -eq 'Sword' -and
              $m.Groups[3].Value -eq '2' -and $m.Groups[4].Value -eq '80' -and $m.Groups[5].Value -eq 'Sword'
        if (-not $ok) {
            Write-Host "NG  game_data: データのアセットを読めないか、値が違います (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_data: DataRef<Item> で Sword (120) を読み、名指されない Shield も入って rm::Data::All が 2 つ・Find(`"Shield`") が 80 でした"
        }
    }
}

# シーンの切り替えの演出 (docs/SCENE_TRANSITION.md): テンプレート 「ゲーム」 に 2 つのシーン (Main・Next) を作る。Main の
# TransitionGo は BeginPlay で rm::Game::LoadScene("Next", rm::Transition::CrossFade(0.01f)) を頼み、すぐ 2 つ目を頼む (捨てられる)。
# 前の画面を写した次のフレームで Next に切り替わり、その TransitionNext は BeginPlay で演出の途中 (Transitioning) を、
# 演出が終わった後の Tick で done を game.log に書く (本物のスクリプトの DLL・版 2 の表・書き出したゲームの描く道)。
$dir = Join-Path $work 'game_transition'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_transition: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $scripts = Join-Path $dir 'Project\Assets\Scripts'
    $goHeader = "#pragma once`n#include `"RM.h`"`n`nRM_SCRIPT(Label=`"TransitionGo`")`nstruct TransitionGo {`n    void BeginPlay(rm::Entity self);`n};`n"
    $goSource = "#include `"TransitionGo.h`"`n#include <string>`n`n" +
                "void TransitionGo::BeginPlay(rm::Entity) {`n    const bool first = rm::Game::LoadScene(`"Next`", rm::Transition::CrossFade(0.01f));`n" +
                "    const bool second = rm::Game::LoadScene(`"Main`", rm::Transition::Fade(0.5f));`n" +
                "    rm::Log::Info(std::string(`"TransitionGo: first `") + (first ? `"1`" : `"0`") + `" second `" + (second ? `"1`" : `"0`") + `" busy `" + (rm::Game::Transitioning() ? `"1`" : `"0`"));`n}`n"
    $nextHeader = "#pragma once`n#include `"RM.h`"`n`nRM_SCRIPT(Label=`"TransitionNext`")`nstruct TransitionNext {`n    RM_TRANSIENT() bool told = false;`n" +
                  "    void BeginPlay(rm::Entity self);`n    void Tick(rm::Entity self, float dt);`n};`n"
    $nextSource = "#include `"TransitionNext.h`"`n#include <string>`n`n" +
                  "void TransitionNext::BeginPlay(rm::Entity) {`n    rm::Log::Info(std::string(`"TransitionNext: begin busy `") + (rm::Game::Transitioning() ? `"1`" : `"0`"));`n}`n`n" +
                  "void TransitionNext::Tick(rm::Entity, float) {`n    if (told || rm::Game::Transitioning()) return;`n    told = true;`n    rm::Log::Info(`"TransitionNext: done`");`n}`n"
    [IO.File]::WriteAllText((Join-Path $scripts 'TransitionGo.h'), $goHeader, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'TransitionGo.cpp'), $goSource, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'TransitionNext.h'), $nextHeader, $utf8)
    [IO.File]::WriteAllText((Join-Path $scripts 'TransitionNext.cpp'), $nextSource, $utf8)
    $mainGuid = [Guid]::NewGuid().ToString('N')
    $nextGuid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $dir 'Project\Assets\Scenes'
    New-Item -ItemType Directory -Force $scenes | Out-Null
    foreach ($s in @(@('Main', $mainGuid, 'TransitionGo'), @('Next', $nextGuid, 'TransitionNext'))) {
        $scene = '{"kind": "rm_engine.scene", "format": 2, "nextId": 2, "entities": [{"id": 1, "parent": 0, "name": "' + $s[0] + '", "active": true, "components": [' +
                 '{"type": "rm::space3d::Transform", "data": {}}, {"type": "' + $s[2] + '", "data": {}}]}]}'
        [IO.File]::WriteAllText((Join-Path $scenes "$($s[0]).rmscene"), $scene, $utf8)
        [IO.File]::WriteAllText((Join-Path $scenes "$($s[0]).rmscene.meta"), "{`"guid`": `"$($s[1])`", `"name`": `"$($s[0]).rmscene`"}", $utf8)
    }
    $doc = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $entry = [ordered]@{ author = 'rm_engine'; plugin = 'game_production'; software = 'game';
                         data = [ordered]@{ settings = @{ space = '3d' }; sceneList = [ordered]@{ scenes = @($mainGuid, $nextGuid); open = $mainGuid } } }
    $doc | Add-Member -NotePropertyName softwareData -NotePropertyValue @($entry) -Force
    [IO.File]::WriteAllText($rmpf, ($doc | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1 -or -not (Test-Path (Join-Path $game 'Scripts.dll'))) {
        Write-Host "NG  game_transition: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $ok = $r.ExitCode -eq 0 -and $gameLog.Contains('シーンの切り替えの演出: クロスフェード (0.01 秒)') -and
              $gameLog.Contains('TransitionGo: first 1 second 0 busy 1') -and $gameLog.Contains('シーンの切り替えの途中なので、「Main」への切り替えは捨てました') -and
              $gameLog.Contains('シーンを切り替えました: Main → Next') -and $gameLog.Contains('TransitionNext: begin busy 1') -and
              -not $gameLog.Contains('前の画面を写せない')
        if (-not $ok) {
            Write-Host "NG  game_transition: 演出つきの切り替えが動いていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 16 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            $done = if ($gameLog.Contains('TransitionNext: done')) { '・演出が終わりました' } else { '' }
            Write-Host "OK  game_transition: スクリプトの LoadScene(名前, CrossFade) で Main から Next に切り替わり (演出の途中)、2 つ目の頼みは捨てられました$done"
        }
    }
}

# モデルつきの 3D のゲーム: テンプレート 「3D のゲーム」 に docs/samples/models/house.gltf (と 2 枚の
# 絵) をエンティティにつける。書き出しはそれを焼く (エンジンの形式 + DDS)。ゲームはそれを絵つきの
# モデルとして GPU に載せなければならず (game.log)、箱を描いてはいけない。
$dir = Join-Path $work 'game_model'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_3d', 'game_3d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_model: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $models = Join-Path $dir 'Project\Assets\Models'
    New-Item -ItemType Directory -Force $models | Out-Null
    foreach ($f in 'house.gltf', 'house_walls.png', 'roof_tiles.png') { Copy-Item (Join-Path $root "docs\samples\models\$f") $models }
    $guid = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $models 'house.gltf.meta'), "{`"guid`": `"$guid`", `"name`": `"house.gltf`"}", $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Main.rmscene'
    $scene = [IO.File]::ReadAllText($sceneFile, $utf8) | ConvertFrom-Json
    $id = [int]$scene.nextId
    $house = [ordered]@{ id = $id; parent = 0; name = 'House'; active = $true; components = @(
        [ordered]@{ type = 'rm::space3d::Transform'; data = [ordered]@{ position = @(3, 0, 0) } },
        [ordered]@{ type = 'rm::game_x_3d::MeshRenderer'; data = [ordered]@{ model = $guid } }) }
    $scene.entities = @($scene.entities) + @($house)
    $scene.nextId = $id + 1
    [IO.File]::WriteAllText($sceneFile, ($scene | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_model: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $up = [regex]::Match($gameLog, "モデルを GPU に上げました: $guid \(三角形 (\d+)・材質 (\d+)・絵 (\d+)\)")
        if ($r.ExitCode -ne 0 -or -not $up.Success -or [int]$up.Groups[1].Value -lt 1 -or [int]$up.Groups[3].Value -lt 1 -or $gameLog.Contains('箱で描きます')) {
            Write-Host "NG  game_model: モデルが形で上がっていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            $size = [Math]::Round($exe[0].Length / 1KB)
            $pak = [Math]::Round((Get-Item (Join-Path $game 'Game.rmpak')).Length / 1KB)
            Write-Host "OK  game_model: $($exe[0].Name) ($size KB)・Game.rmpak ($pak KB)。モデルを形で GPU に上げました (三角形 $($up.Groups[1].Value)・材質 $($up.Groups[2].Value)・絵 $($up.Groups[3].Value))"
        }
    }
}

# 骨で動く 3D のゲーム: テンプレート 「3D のゲーム」 に docs/samples/models/skinned_arm.gltf (骨 3 本・クリップ
# Wave と Idle) をメッシュとアニメーター (クリップ Wave) でつける。書き出しはモデルを骨とクリップごと焼き
# (.rmmesh の SKEL / SKIN / ANIM)、プラグイン ゲーム制作 × アニメーション を入れる。ゲームは骨のあるモデルとして
# 上げ、アニメーターが時間でクリップを流して骨の行列を計算しなければならない (game.log)。
$dir = Join-Path $work 'game_anim'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_3d', 'game_3d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_anim: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $models = Join-Path $dir 'Project\Assets\Models'
    New-Item -ItemType Directory -Force $models | Out-Null
    Copy-Item (Join-Path $root 'docs\samples\models\skinned_arm.gltf') $models
    $guid = [Guid]::NewGuid().ToString('N')
    # (クリップ Walk はルートモーションを使う: .meta の "clips" の "root"。焼くと .rmmesh の ROOT に入る)
    [IO.File]::WriteAllText((Join-Path $models 'skinned_arm.gltf.meta'), "{`"guid`": `"$guid`", `"name`": `"skinned_arm.gltf`", `"import`": {`"clips`": {`"Walk`": {`"root`": {`"enabled`": true}}}}}", $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Main.rmscene'
    $scene = [IO.File]::ReadAllText($sceneFile, $utf8) | ConvertFrom-Json
    $id = [int]$scene.nextId
    $arm = [ordered]@{ id = $id; parent = 0; name = 'Arm'; active = $true; components = @(
        [ordered]@{ type = 'rm::space3d::Transform'; data = [ordered]@{ position = @(0, 0, 0) } },
        [ordered]@{ type = 'rm::game_x_3d::MeshRenderer'; data = [ordered]@{ model = $guid } },
        [ordered]@{ type = 'rm::game_x_animation::Animator'; data = [ordered]@{ clip = 'Wave' } }) }
    # 歩く物: クリップ Walk のルートモーションで Transform が前へ動く (docs/ANIMATION.md 7-1)。
    $walker = [ordered]@{ id = $id + 1; parent = 0; name = 'Walker'; active = $true; components = @(
        [ordered]@{ type = 'rm::space3d::Transform'; data = [ordered]@{ position = @(3, 0, 0) } },
        [ordered]@{ type = 'rm::game_x_3d::MeshRenderer'; data = [ordered]@{ model = $guid } },
        [ordered]@{ type = 'rm::game_x_animation::Animator'; data = [ordered]@{ clip = 'Walk' } }) }
    $scene.entities = @($scene.entities) + @($arm) + @($walker)
    $scene.nextId = $id + 2
    [IO.File]::WriteAllText($sceneFile, ($scene | ConvertTo-Json -Depth 20), $utf8)
    # (エディターでアニメーターを使うプロジェクトは、使うプラグインを .rmpf に記録する。書き出しの確かめは記録された
    # プラグインを入れてから書き出す)
    $project = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $project.plugins = @($project.plugins) + @([ordered]@{ author = 'rm_engine'; name = 'game_x_animation' })
    [IO.File]::WriteAllText($rmpf, ($project | ConvertTo-Json -Depth 30), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        # (エディターのログは次の書き出しが上書きする: ここで写しておく)
        $kept = Join-Path $dir 'editor_export.log'
        Copy-Item $log $kept -ErrorAction SilentlyContinue
        Write-Host "NG  game_anim: 書き出せませんでした (終了コード $($p.ExitCode))。$kept を見てください"
        Get-Content $kept -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $skinned = [regex]::Match($gameLog, "骨のあるモデルです: $guid \(骨 (\d+) 本・クリップ (\d+) 個\)")
        $moved = [regex]::Match($gameLog, 'アニメーター: 「Arm」がクリップ「Wave」で骨 (\d+) 本を動かしました \(([\d.]+) 秒\)')
        $walked = [regex]::Match($gameLog, 'アニメーター: 「Walker」をルートモーションで ([\d.]+) m 動かしました')
        if ($r.ExitCode -ne 0 -or -not $skinned.Success -or -not $moved.Success -or [int]$moved.Groups[1].Value -lt 1 -or -not $walked.Success -or $gameLog.Contains('箱で描きます')) {
            Write-Host "NG  game_anim: アニメーターが骨を動かしていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_anim: 骨のあるモデル (骨 $($skinned.Groups[1].Value) 本・クリップ $($skinned.Groups[2].Value) 個) を上げ、アニメーターがクリップ Wave で骨 $($moved.Groups[1].Value) 本を動かしました ($($moved.Groups[2].Value) 秒)。Walker はルートモーションで $($walked.Groups[1].Value) m 進みました"
        }
    }
}

}
if (In-Part 4) {
# マテリアルつきの 3D のゲーム: テンプレート 「3D のゲーム」 の箱に、色の絵 (docs/samples/models/house_walls.png)
# を持つマテリアル (Assets/Materials/Red.rmmat) を付ける。書き出しはマテリアルとその絵を焼き (DDS)、ゲームは
# それを読んで、絵つきで GPU に載せなければならない (game.log)。
# もう 1 つの箱には、見本のシェーダー (docs/samples/shaders/Hologram.rmshader) と、その絵の欄に同じ絵を持つマテリアル
# (Holo.rmmat)。書き出しは .rmshader をそのまま入れ、絵の欄の絵を焼く。ゲームはシェーダーをコンパイルして描く (game.log)。
$dir = Join-Path $work 'game_material'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_3d', 'game_3d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_material: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $images = Join-Path $dir 'Project\Assets\Images'
    $materials = Join-Path $dir 'Project\Assets\Materials'
    New-Item -ItemType Directory -Force $images, $materials | Out-Null
    Copy-Item (Join-Path $root 'docs\samples\models\house_walls.png') $images
    $imageGuid = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $images 'house_walls.png.meta'), "{`"guid`": `"$imageGuid`", `"name`": `"house_walls.png`"}", $utf8)
    $matGuid = [Guid]::NewGuid().ToString('N')
    $mat = [ordered]@{ kind = 'rm_engine.material'; format = 1; color = @(1, 0.2, 0.2, 1); colorImage = $imageGuid; metallic = 0.3; tiling = @(2, 2) }
    [IO.File]::WriteAllText((Join-Path $materials 'Red.rmmat'), ($mat | ConvertTo-Json -Depth 5), $utf8)
    [IO.File]::WriteAllText((Join-Path $materials 'Red.rmmat.meta'), "{`"guid`": `"$matGuid`", `"name`": `"Red.rmmat`"}", $utf8)
    $shaders = Join-Path $dir 'Project\Assets\Shaders'
    New-Item -ItemType Directory -Force $shaders | Out-Null
    Copy-Item (Join-Path $root 'docs\samples\shaders\Hologram.rmshader') $shaders
    $shaderGuid = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $shaders 'Hologram.rmshader.meta'), "{`"guid`": `"$shaderGuid`", `"name`": `"Hologram.rmshader`"}", $utf8)
    $holoGuid = [Guid]::NewGuid().ToString('N')
    $holo = [ordered]@{ kind = 'rm_engine.material'; format = 1; alpha = 'Blend'; shader = $shaderGuid; shaderValues = @(
        [ordered]@{ name = 'pattern'; value = @(0, 0, 0, 0); image = $imageGuid },
        [ordered]@{ name = 'lines'; value = @(20, 0, 0, 0); image = '' }) }
    [IO.File]::WriteAllText((Join-Path $materials 'Holo.rmmat'), ($holo | ConvertTo-Json -Depth 5), $utf8)
    [IO.File]::WriteAllText((Join-Path $materials 'Holo.rmmat.meta'), "{`"guid`": `"$holoGuid`", `"name`": `"Holo.rmmat`"}", $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Main.rmscene'
    $scene = [IO.File]::ReadAllText($sceneFile, $utf8) | ConvertFrom-Json
    $id = [int]$scene.nextId
    $box = [ordered]@{ id = $id; parent = 0; name = 'RedBox'; active = $true; components = @(
        [ordered]@{ type = 'rm::space3d::Transform'; data = [ordered]@{ position = @(-3, 0.5, 0) } },
        [ordered]@{ type = 'rm::game_x_3d::MeshRenderer'; data = [ordered]@{ shape = 'Box'; materials = @($matGuid) } }) }
    $holoBox = [ordered]@{ id = $id + 1; parent = 0; name = 'HoloBox'; active = $true; components = @(
        [ordered]@{ type = 'rm::space3d::Transform'; data = [ordered]@{ position = @(3, 0.5, 0) } },
        [ordered]@{ type = 'rm::game_x_3d::MeshRenderer'; data = [ordered]@{ shape = 'Box'; materials = @($holoGuid) } }) }
    $scene.entities = @($scene.entities) + @($box) + @($holoBox)
    $scene.nextId = $id + 2
    [IO.File]::WriteAllText($sceneFile, ($scene | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_material: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $up = [regex]::Match($gameLog, "マテリアルを GPU に上げました: $matGuid \(絵 (\d+)\)")
        $holoUp = [regex]::Match($gameLog, "マテリアルを GPU に上げました: $holoGuid \(絵 (\d+)\)")
        $shaded = $gameLog.Contains("マテリアルのシェーダーで描きます: $holoGuid (シェーダー $shaderGuid・数の欄 5・光なし)")
        if ($r.ExitCode -ne 0 -or -not $up.Success -or [int]$up.Groups[1].Value -lt 1 -or $gameLog.Contains('マテリアルを読めない') -or $gameLog.Contains('マテリアルの絵を') -or
            -not $holoUp.Success -or [int]$holoUp.Groups[1].Value -lt 1 -or -not $shaded -or $gameLog.Contains('マテリアルのシェーダー「') -or $gameLog.Contains('材質のシェーダーを作れません')) {
            Write-Host "NG  game_material: マテリアルが絵つきで上がっていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            $size = [Math]::Round($exe[0].Length / 1KB)
            $pak = [Math]::Round((Get-Item (Join-Path $game 'Game.rmpak')).Length / 1KB)
            Write-Host "OK  game_material: $($exe[0].Name) ($size KB)・Game.rmpak ($pak KB)。マテリアル (Red.rmmat) を絵 $($up.Groups[1].Value) 枚つきで GPU に上げ、Holo.rmmat をシェーダー (Hologram.rmshader・絵の欄 $($holoUp.Groups[1].Value) 枚) で描きました"
        }
    }
}

# 画像つきの 2D のゲームのスプライト: ファイルをそのまま、前に大きさと取り込みの設定をつけて
# (ここでは くっきり と 大きさの上限 64): ゲームはそれを小さく、くっきり読み、ファイル自身の
# 大きさも知っている。
$dir = Join-Path $work 'game_sprite'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_2d', 'game_2d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_sprite: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $images = Join-Path $dir 'Project\Assets\Images'
    New-Item -ItemType Directory -Force $images | Out-Null
    Copy-Item (Join-Path $root 'docs\samples\models\house_walls.png') $images
    $guid = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $images 'house_walls.png.meta'), "{`"guid`": `"$guid`", `"name`": `"house_walls.png`", `"import`": {`"sharp`": true, `"maxSize`": 64}}", $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Main.rmscene'
    $scene = [IO.File]::ReadAllText($sceneFile, $utf8) | ConvertFrom-Json
    $id = [int]$scene.nextId
    $wall = [ordered]@{ id = $id; parent = 0; name = 'Wall'; active = $true; components = @(
        [ordered]@{ type = 'rm::space2d::Transform2D'; data = [ordered]@{ position = @(2, 0) } },
        [ordered]@{ type = 'rm::game_x_2d::Sprite'; data = [ordered]@{ image = $guid } }) }
    $scene.entities = @($scene.entities) + @($wall)
    $scene.nextId = $id + 1
    [IO.File]::WriteAllText($sceneFile, ($scene | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_sprite: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $read = [regex]::Match($gameLog, "画像を読みました: $guid \((\d+) x (\d+)・くっきり・(\d+) x (\d+) に縮めて\)")
        $fits = $read.Success -and [int]$read.Groups[1].Value -gt 64 -and [Math]::Max([int]$read.Groups[3].Value, [int]$read.Groups[4].Value) -le 64
        if ($r.ExitCode -ne 0 -or -not $fits) {
            Write-Host "NG  game_sprite: スプライトの画像を読めていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            $size = [Math]::Round($exe[0].Length / 1KB)
            $pak = [Math]::Round((Get-Item (Join-Path $game 'Game.rmpak')).Length / 1KB)
            Write-Host "OK  game_sprite: $($exe[0].Name) ($size KB)・Game.rmpak ($pak KB)。画像 ($($read.Groups[1].Value) x $($read.Groups[2].Value)) を上限 64 に縮めて・くっきりで読みました"
        }
    }
}

# 2D のコマ送り (docs/ANIMATION.md 7-4): コマのクリップ集 (.rmframes) と状態とルール (.rmanim) を持つスプライトの
# アニメーター。画像はクリップ集だけが指す (書き出しが中の参照をたどって入れる)。
$dir = Join-Path $work 'game_anim2d'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_2d', 'game_2d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_anim2d: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $anims = Join-Path $dir 'Project\Assets\Animations'
    New-Item -ItemType Directory -Force $anims | Out-Null
    Copy-Item (Join-Path $root 'docs\samples\models\house_walls.png') (Join-Path $anims 'sheet.png')
    $image = [Guid]::NewGuid().ToString('N')
    $frames = [Guid]::NewGuid().ToString('N')
    $rules = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $anims 'sheet.png.meta'), "{`"guid`": `"$image`", `"name`": `"sheet.png`"}", $utf8)
    [IO.File]::WriteAllText((Join-Path $anims 'hero.rmframes'), "{`"kind`": `"rm_engine.frame_clips`", `"image`": `"$image`", `"columns`": 4, `"rows`": 2, `"clips`": [{`"name`": `"idle`", `"frames`": [0]}, {`"name`": `"walk`", `"frames`": [2, 3, 4, 5], `"framesPerSecond`": 30}]}", $utf8)
    [IO.File]::WriteAllText((Join-Path $anims 'hero.rmframes.meta'), "{`"guid`": `"$frames`", `"name`": `"hero.rmframes`"}", $utf8)
    [IO.File]::WriteAllText((Join-Path $anims 'hero.rmanim'), '{"kind": "rm_engine.animator_rules", "states": [{"name": "Move", "clip": "walk"}]}', $utf8)
    [IO.File]::WriteAllText((Join-Path $anims 'hero.rmanim.meta'), "{`"guid`": `"$rules`", `"name`": `"hero.rmanim`"}", $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Main.rmscene'
    $scene = [IO.File]::ReadAllText($sceneFile, $utf8) | ConvertFrom-Json
    $id = [int]$scene.nextId
    $hero = [ordered]@{ id = $id; parent = 0; name = 'Hero'; active = $true; components = @(
        [ordered]@{ type = 'rm::space2d::Transform2D'; data = [ordered]@{ position = @(0, 0) } },
        [ordered]@{ type = 'rm::game_x_2d::Sprite'; data = [ordered]@{} },
        [ordered]@{ type = 'rm::game_x_animation2d::SpriteAnimator'; data = [ordered]@{ rules = $rules; clips = $frames } }) }
    $scene.entities = @($scene.entities) + @($hero)
    $scene.nextId = $id + 1
    [IO.File]::WriteAllText($sceneFile, ($scene | ConvertTo-Json -Depth 20), $utf8)
    $project = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $project.plugins = @($project.plugins) + @([ordered]@{ author = 'rm_engine'; name = 'game_x_animation2d' })
    [IO.File]::WriteAllText($rmpf, ($project | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_anim2d: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $moved = [regex]::Match($gameLog, 'スプライトのアニメーター: 「Hero」がクリップ「walk」のコマ (\d+) を見せました \(([\d.]+) 秒\)')
        $image2 = $gameLog -match "画像を読みました: $image"
        if ($r.ExitCode -ne 0 -or -not $moved.Success -or -not $image2) {
            Write-Host "NG  game_anim2d: コマ送りが動いていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_anim2d: .rmframes と .rmanim を読み、状態 Move のクリップ walk のコマ $($moved.Groups[1].Value) を見せました ($($moved.Groups[2].Value) 秒)"
        }
    }
}

# タイルマップ (docs/TILEMAP.md 段階 1): 2D のゲームに、見本のタイルセット (docs/samples/tiles) と、グリッドと
# 塗った層を置いて書き出す。.rmtileset はシーンが名指すアセットとして入り、その中の画像も (CollectAssets が
# アセットの中の ID をたどる) 焼いて入る。ゲームは層を描くときにタイルセットとその画像を読む (game.log)。
$dir = Join-Path $work 'game_tilemap'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_2d', 'game_2d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_tilemap: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    # プロジェクトが使うプラグインに「タイルマップ」を記録する (書き出しが入れる。つなぎ「ゲーム制作 × タイルマップ」も一緒に)。
    $proj = [IO.File]::ReadAllText($rmpf, $utf8) | ConvertFrom-Json
    $proj.plugins = @($proj.plugins) + @([ordered]@{ author = 'rm_engine'; name = 'tilemap' }, [ordered]@{ author = 'rm_engine'; name = 'physics' },
        [ordered]@{ author = 'rm_engine'; name = 'navigation' }, [ordered]@{ author = 'rm_engine'; name = 'game_x_navigation' })
    [IO.File]::WriteAllText($rmpf, ($proj | ConvertTo-Json -Depth 20), $utf8)
    $tiles = Join-Path $dir 'Project\Assets\Tiles'
    New-Item -ItemType Directory -Force $tiles | Out-Null
    Copy-Item (Join-Path $root 'docs\samples\tiles\sample_tiles_16px.png') $tiles
    $imageGuid = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $tiles 'sample_tiles_16px.png.meta'), "{`"guid`": `"$imageGuid`", `"name`": `"sample_tiles_16px.png`", `"import`": {`"sharp`": true}}", $utf8)
    $setGuid = [Guid]::NewGuid().ToString('N')
    [IO.File]::WriteAllText((Join-Path $tiles 'Ground.rmtileset'), "{`"kind`": `"rm_engine.tileset`", `"format`": 1, `"sources`": [{`"id`": 1, `"name`": `"見本`", `"image`": `"$imageGuid`", `"tileWidth`": 16, `"tileHeight`": 16}], `"tiles`": [{`"source`": 1, `"column`": 0, `"row`": 0, `"shape`": `"Full`"}]}", $utf8)
    [IO.File]::WriteAllText((Join-Path $tiles 'Ground.rmtileset.meta'), "{`"guid`": `"$setGuid`", `"name`": `"Ground.rmtileset`"}", $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Main.rmscene'
    $scene = [IO.File]::ReadAllText($sceneFile, $utf8) | ConvertFrom-Json
    $id = [int]$scene.nextId
    # 区画 (0, 0) の下の 2 行: 草 (絵の元 1 の 0 列 0 行 = 65536) と土 (1 列 = 65537)。区画 (-1, 0) にも草を 1 行。
    $grid = [ordered]@{ id = $id; parent = 0; name = 'Tilemap'; active = $true; components = @(
        [ordered]@{ type = 'rm::space2d::Transform2D'; data = [ordered]@{ position = @(-8, -4) } },
        [ordered]@{ type = 'rm::game_x_tilemap::TileGrid'; data = [ordered]@{ cellSize = @(1, 1); externalData = $true } }) }
    $layer = [ordered]@{ id = $id + 1; parent = $id; name = 'Ground'; active = $true; components = @(
        [ordered]@{ type = 'rm::space2d::Transform2D'; data = [ordered]@{} },
        [ordered]@{ type = 'rm::game_x_tilemap::TileLayer'; data = [ordered]@{ tileset = $setGuid; chunk = 32; chunks = @(
            [ordered]@{ x = -1; y = 0; cells = '65536*32,0*992' },
            [ordered]@{ x = 0; y = 0; cells = '65537*32,65536*32,0*960' }) } }) }
    # 段階 2: 草 (0 列 0 行) は当たりの形「全部」。その上に落ちる箱 (物理): 区画の当たりが物理の動かない形になる。
    $box = [ordered]@{ id = $id + 2; parent = 0; name = 'Crate'; active = $true; components = @(
        [ordered]@{ type = 'rm::space2d::Transform2D'; data = [ordered]@{ position = @(-3, 0) } },
        [ordered]@{ type = 'rm::physics::Collider2D'; data = [ordered]@{} },
        [ordered]@{ type = 'rm::physics::Rigidbody'; data = [ordered]@{} }) }
    # ナビ 段階 5: マス目の動く者 (タイルマップ × ナビがタイルからマス目を作る)。
    $walker = [ordered]@{ id = $id + 3; parent = 0; name = 'Walker'; active = $true; components = @(
        [ordered]@{ type = 'rm::space2d::Transform2D'; data = [ordered]@{ position = @(-7.5, -3.5) } },
        [ordered]@{ type = 'rm::game_x_navigation::NavGridAgent'; data = [ordered]@{} }) }
    $scene.entities = @($scene.entities) + @($grid, $layer, $box, $walker)
    $scene.nextId = $id + 4
    [IO.File]::WriteAllText($sceneFile, ($scene | ConvertTo-Json -Depth 20), $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_tilemap: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        # 当たりは物理の固定の刻みで作る (--smoke はゲームの時間を 0.1 秒は進めるので刻みは来る)。
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $collided = $gameLog -match '物理: ほかのプラグインの動かない形を 2 個作りました'
        $readSet = $gameLog -match "タイルの層: タイルセット \($setGuid\) を読みました \(絵の元 1 枚\)"
        $readImage = $gameLog -match "画像を読みました: $imageGuid \(64 x 48・くっきり"
        $gridRead = $gameLog -match 'ナビ: マス目を読みました \(1 個'
        # 段階 6: 区画は SceneData のファイルに出て .rmpak に入り、ゲームはまわりの区画だけを読む。
        $streamed = $gameLog -match 'タイル: 外のファイルから区画を 2 個読みました'
        if ($r.ExitCode -ne 0 -or -not $readSet -or -not $readImage -or -not $collided -or -not $gridRead -or -not $streamed) {
            Write-Host "NG  game_tilemap: タイルの層のタイルセット・画像・当たり・ナビのマス目・外の区画を読めていません (終了コード $($r.ExitCode)・タイルセット $readSet・画像 $readImage・当たり $collided・マス目 $gridRead・区画 $streamed)"
            $gameLog -split "`n" | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            $size = [Math]::Round($exe[0].Length / 1KB)
            $pak = [Math]::Round((Get-Item (Join-Path $game 'Game.rmpak')).Length / 1KB)
            Write-Host "OK  game_tilemap: $($exe[0].Name) ($size KB)・Game.rmpak ($pak KB)。タイルの層がタイルセットとその画像 (64 x 48) を読み、外のファイルに出した 2 つの区画を読んで当たりが物理の動かない形になり、ナビのマス目ができました"
        }
    }
}

# テンプレート「タイルマップの見本 (2D)」: スクリプト (Hero2D: RMTilemap.h) がビルドでき、タイルと仕掛けと
# 2D のキャラクターのあるゲームが書き出して起動する。
$dir = Join-Path $work 'game_tilemap_sample'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_tilemap', 'tilemap_2d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_tilemap_sample: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_tilemap_sample: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $ok = $r.ExitCode -eq 0 -and $gameLog -match 'タイルの層: タイルセット \(e63d40bf91c55e7ab203142536475869\) を読みました \(絵の元 2 枚\)' -and
              $gameLog -match '物理: ほかのプラグインの動かない形を' -and -not ($gameLog -match '使えない|読めません|落ちました')
        if (-not $ok) {
            Write-Host "NG  game_tilemap_sample: タイルや仕掛けが動いていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_tilemap_sample: 見本のテンプレートを書き出し、タイルと当たり (仕掛け) とスクリプトのゲームが起動しました"
        }
    }
}

# シーンが 2 つ (テンプレート 「シーンを切り替える見本」: Title -> Stage、スクリプトの GoToScene):
# どちらも入り、ゲームは最初のシーンで始まり、書き出したゲームでスクリプトの Game::LoadScene が
# 切り替える (「自動で切り替える (秒)」 をここで決めるので、--smoke はキーなしで切り替わる)。
$dir = Join-Path $work 'game_scenes'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_x_2d', 'scenes_2d', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_scenes: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Title.rmscene'
    $text = [IO.File]::ReadAllText($sceneFile, $utf8) -replace '"after": 0', '"after": 0.000001'
    [IO.File]::WriteAllText($sceneFile, $text, $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_scenes: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $ok = $r.ExitCode -eq 0 -and $gameLog.Contains('シーン 2 個。最初のシーン: Title') -and $gameLog.Contains('シーンを切り替えました: Title → Stage') -and
              $gameLog.Contains('シーン「Title」を出ます') -and $gameLog.Contains('シーン「Stage」(2 / 2)')
        if (-not $ok) {
            Write-Host "NG  game_scenes: シーンが切り替わっていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_scenes: 2 つのシーンを書き出し、Title から始まって Game::LoadScene で Stage に切り替わりました (EndPlay → BeginPlay)"
        }
    }
}

# ゲーム UI (テンプレート 「ゲーム UI の見本」: Title の はじめる ボタン -> スコアの文字と HP バーの
# ある Game): UI のプラグインが入り (部品はシーンの中)、スクリプトは RMUI.h と OnClick でビルドでき、
# UI は 2D の絵の上に描かれ、はじめる で Title -> Game に切り替わる (「自動で押す (秒)」 をここで
# 決める: --smoke はキーを押さないので、スクリプトが自分の OnClick を呼ぶ)。
$dir = Join-Path $work 'game_ui'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_ui', 'ui_sample', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  game_ui: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Title.rmscene'
    $text = [IO.File]::ReadAllText($sceneFile, $utf8) -replace '"after": 0', '"after": 0.000001'
    [IO.File]::WriteAllText($sceneFile, $text, $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  game_ui: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        # 入力の部品 (入力欄・スライダー・トグル・スクロール) も読めて、スクリプトの rm::UI がその値を読める (見本の ControlValue)。
        $ok = $r.ExitCode -eq 0 -and $gameLog.Contains('シーン 4 個。最初のシーン: Title') -and $gameLog.Contains('「はじめる」が押されました') -and
              $gameLog.Contains('シーンを切り替えました: Title → Game') -and -not $gameLog.Contains('rm::game_ui::') -and
              $gameLog.Contains('入力の部品の見本: 名前 = 「RM」') -and $gameLog.Contains('入力の部品の見本: 音量 = 0.70') -and
              $gameLog.Contains('入力の部品の見本: 効果音 = 1.00')
        if (-not $ok) {
            Write-Host "NG  game_ui: UI の見本が動いていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  game_ui: UI の見本を書き出し、UI の部品 (入力欄・スライダー・トグル・スクロールも) が読めて、はじめるの OnClick で Title から Game に切り替わりました"
        }
    }
}

# キー設定の画面 (「ゲーム UI の見本」のシーン KeyConfig。HOW_TO_TRY 7-100): 最初のシーンを KeyConfig にし、「自動で試す」を
# オンにして書き出す。スクリプトは入力の部品の版 4 (rm::Input::RowControl / SetRowControl / PlacesUsing) でビルドでき、
# ジャンプのキーを J に変え、攻撃も J にすると J を使う所が 2 か所、パッドのボタンはキーの列に入らず、既定に戻すと Space。
$dir = Join-Path $work 'key_config'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_ui', 'ui_sample', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  key_config: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $keyGuid = 'c8d1c9d114d2409c8859f4b89bf1855c'
    $text = [IO.File]::ReadAllText($rmpf, $utf8) -replace '"first"(\s*):(\s*)"[0-9a-f]{32}"', "`"first`"`$1:`$2`"$keyGuid`""
    [IO.File]::WriteAllText($rmpf, $text, $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\KeyConfig.rmscene'
    $text = [IO.File]::ReadAllText($sceneFile, $utf8) -replace '"selfTest": false', '"selfTest": true'
    [IO.File]::WriteAllText($sceneFile, $text, $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  key_config: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $ok = $r.ExitCode -eq 0 -and $gameLog.Contains('最初のシーン: KeyConfig') -and
              $gameLog.Contains('キー設定の見本: ボタン 14 個。ジャンプのキー Space → J、J を使う所 2 か所、既定に戻して Space') -and
              $gameLog.Contains('キー設定の見本: 試しました (OK)') -and -not $gameLog.Contains('rm::game_ui::') -and -not $gameLog.Contains('キー設定の画面」のスクリプトがありません')
        if (-not $ok) {
            Write-Host "NG  key_config: キー設定の画面の見本が動いていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  key_config: キー設定の画面の見本を書き出し、スクリプトが割り当てを変えて (ジャンプのキー Space → J)、同じキーの 2 か所を数え、既定に戻しました"
        }
    }
}

# 設定の画面 (「ゲーム UI の見本」のシーン Options。HOW_TO_TRY 7-200): 遊ぶ人の設定 (options.json の "display") が枠なしの全画面の
# ときに、窓がその形で始まり、「自動で試す」のスクリプトがウィンドウに変えると窓が小さくなり、答えが無いと全画面に戻る。
$dir = Join-Path $work 'player_options'
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_ui', 'ui_sample', "`"$dir`"") -PassThru | Wait-Limited -Seconds 1800
$rmpf = Join-Path $dir 'Project\Project.rmpf'
if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) {
    Write-Host "NG  player_options: プロジェクトを作れませんでした。$log を見てください"
    $failed++
} else {
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $text = [IO.File]::ReadAllText($rmpf, $utf8) -replace '"first"(\s*):(\s*)"[0-9a-f]{32}"', "`"first`"`$1:`$2`"d4a7e2b85c3f4e61a90b7d28c6f1530e`""
    [IO.File]::WriteAllText($rmpf, $text, $utf8)
    $sceneFile = Join-Path $dir 'Project\Assets\Scenes\Options.rmscene'
    $text = [IO.File]::ReadAllText($sceneFile, $utf8) -replace '"selfTest": false', '"selfTest": true'
    [IO.File]::WriteAllText($sceneFile, $text, $utf8)
    $game = Join-Path $dir 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    $exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
    if ($p.ExitCode -ne 0 -or $exe.Count -ne 1) {
        Write-Host "NG  player_options: 書き出せませんでした (終了コード $($p.ExitCode))。$log を見てください"
        $failed++
    } else {
        # 置くのはこのゲームのセーブの所。前からあったファイルは後で戻し、無かったものは消す。
        $optionsHome = Join-Path $env:LOCALAPPDATA $exe[0].BaseName
        $madeHome = -not (Test-Path $optionsHome)
        $optionsFile = Join-Path $optionsHome 'Saves\options.json'
        New-Item -ItemType Directory -Force (Split-Path $optionsFile) | Out-Null
        $before = if (Test-Path $optionsFile) { [IO.File]::ReadAllBytes($optionsFile) } else { $null }
        [IO.File]::WriteAllText($optionsFile, '{"kind": "rm_engine.player_options", "format": 1, "groups": {"display": {"mode": "Borderless", "vsync": false, "targetFps": 144}}}', $utf8)
        $r = Start-Process -FilePath $exe[0].FullName -ArgumentList '--smoke' -PassThru | Wait-Limited -Seconds 180
        if ($madeHome -and $Part -eq 0) { Remove-Item -Recurse -Force $optionsHome -ErrorAction SilentlyContinue }
        elseif ($before) { [IO.File]::WriteAllBytes($optionsFile, $before) }
        else { Remove-Item $optionsFile -ErrorAction SilentlyContinue }
        $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
        $shapes = [regex]::Matches($gameLog, '画面: (\S+)・(\d+) x (\d+) ピクセル・垂直同期 なし・目標 144 FPS')
        $ok = $r.ExitCode -eq 0 -and $gameLog.Contains('最初のシーン: Options') -and $gameLog.Contains('設定の画面の見本: 枠なしの全画面 → ウィンドウ') -and
              $gameLog.Contains('設定の画面の見本: 試しました (OK)') -and $shapes.Count -eq 3 -and
              $shapes[0].Groups[1].Value -eq '枠なしの全画面' -and $shapes[1].Groups[1].Value -eq 'ウィンドウ' -and $shapes[2].Groups[1].Value -eq '枠なしの全画面' -and
              [int]$shapes[1].Groups[2].Value -lt [int]$shapes[0].Groups[2].Value -and $shapes[2].Groups[2].Value -eq $shapes[0].Groups[2].Value
        if (-not $ok) {
            Write-Host "NG  player_options: 遊ぶ人の設定の画面が効いていません (終了コード $($r.ExitCode))"
            $gameLog -split "`n" | Select-Object -Last 14 | ForEach-Object { Write-Host "    $_" }
            $failed++
        } else {
            Write-Host "OK  player_options: options.json の形 (枠なしの全画面 $($shapes[0].Groups[2].Value) x $($shapes[0].Groups[3].Value)) で始まり、ウィンドウ ($($shapes[1].Groups[2].Value) x $($shapes[1].Groups[3].Value)) に変えて、答えが無いので元に戻りました"
        }
    }
}

# Alt+Enter と描く細かさ (HOW_TO_TRY 7-201): 上で書き出した 3D の見本を、遊ぶ人の設定 (ウィンドウ・細かさ 50%) を置いて見えない窓で
# 動かし、その窓に Alt+Enter の知らせを送る。窓が全画面に変わり、3D は半分の大きさのまま描き、表示のしかただけが options.json に残る。
$game = Join-Path $work 'game_3d\Game'
$exe = @(Get-ChildItem $game -Filter *.exe -ErrorAction SilentlyContinue)
if ($exe.Count -ne 1) {
    Write-Host 'NG  alt_enter: 3D の見本の書き出したゲームがありません'
    $failed++
} else {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class RmCheckWindow {
    delegate bool Each(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(Each each, IntPtr data);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextLength(IntPtr window);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    // そのプロセスの、題名のある窓 (見えない窓も) に Alt+Enter を送る。false: まだ窓が無い。
    public static bool AltEnter(int process) {
        IntPtr found = IntPtr.Zero;
        EnumWindows((window, data) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner != (uint)process || GetWindowTextLength(window) == 0) return true;
            found = window;
            return false;
        }, IntPtr.Zero);
        return found != IntPtr.Zero && PostMessage(found, 0x0104, (IntPtr)13, (IntPtr)(1 << 29));
    }
}
'@
    $utf8 = New-Object System.Text.UTF8Encoding $false
    $optionsHome = Join-Path $env:LOCALAPPDATA $exe[0].BaseName
    $madeHome = -not (Test-Path $optionsHome)
    $optionsFile = Join-Path $optionsHome 'Saves\options.json'
    New-Item -ItemType Directory -Force (Split-Path $optionsFile) | Out-Null
    $before = if (Test-Path $optionsFile) { [IO.File]::ReadAllBytes($optionsFile) } else { $null }
    [IO.File]::WriteAllText($optionsFile, '{"kind": "rm_engine.player_options", "format": 1, "groups": {"display": {"mode": "Windowed"}, "graphics": {"renderScale": 50}}}', $utf8)
    $p = Start-Process -FilePath $exe[0].FullName -ArgumentList @('--bench', '60') -PassThru
    $sent = $false
    while (-not $sent -and -not $p.HasExited) {
        $sent = [RmCheckWindow]::AltEnter($p.Id)
        if (-not $sent) { Start-Sleep -Milliseconds 5 }
    }
    $r = $p | Wait-Limited -Seconds 180
    $saved = [IO.File]::ReadAllText($optionsFile, $utf8)
    if ($madeHome -and $Part -eq 0) { Remove-Item -Recurse -Force $optionsHome -ErrorAction SilentlyContinue }
    elseif ($before) { [IO.File]::WriteAllBytes($optionsFile, $before) }
    else { Remove-Item $optionsFile -ErrorAction SilentlyContinue }
    $gameLog = [IO.File]::ReadAllText((Join-Path $game 'game.log'), $utf8)
    $shapes = [regex]::Matches($gameLog, '画面: (\S+)・(\d+) x (\d+) ピクセル')
    $scale = [regex]::Match($gameLog, '3D を描く細かさ: 画面の 50% \((\d+) x (\d+) ピクセル\)')
    $ok = $r.ExitCode -eq 0 -and $sent -and $shapes.Count -eq 2 -and $shapes[0].Groups[1].Value -eq 'ウィンドウ' -and $shapes[1].Groups[1].Value -eq 'フルスクリーン' -and
          $scale.Success -and [Math]::Abs([int]$scale.Groups[1].Value * 2 - [int]$shapes[1].Groups[2].Value) -le 1 -and
          $saved -match '"mode":\s*"Fullscreen"' -and $saved -match '"renderScale":\s*50'
    if (-not $ok) {
        Write-Host "NG  alt_enter: Alt+Enter の切り替えか、描く細かさが効いていません (終了コード $($r.ExitCode)・送った: $sent)"
        Write-Host "    $saved"
        $gameLog -split "`n" | Select-Object -Last 14 | ForEach-Object { Write-Host "    $_" }
        $failed++
    } else {
        Write-Host "OK  alt_enter: 書き出した 3D の見本が Alt+Enter でフルスクリーン ($($shapes[1].Groups[2].Value) x $($shapes[1].Groups[3].Value)) になり、3D は 50% ($($scale.Groups[1].Value) x $($scale.Groups[2].Value)) で描き、表示のしかたを options.json に残しました"
    }
}
}

if ($failed -gt 0) { Write-Host "check_export: $failed 個が失敗しました (作業フォルダは残してあります: $work)"; exit 1 }
# 通ったので作業フォルダを消す。終わったばかりのゲームのファイルが少しの間つかまれていることがあるので、数回試す。
# 消せなくても検査の結果は変えない。
for ($i = 0; $i -lt 5 -and (Test-Path -LiteralPath $work); $i++) {
    if ($i -gt 0) { Start-Sleep -Milliseconds 500 }
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
if (Test-Path -LiteralPath $work) { Write-Host "check_export: 作業フォルダを消せませんでした: $work" }
Write-Host 'check_export: すべて書き出して起動できました'
exit 0
