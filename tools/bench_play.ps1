# エディターで見本のプロジェクトを Play して、1 コマの時間の内訳 (プロファイラ) を測る。画面を見なくてよい
# (エディターを見えない窓で開いて (RM_BENCH_HIDDEN=1)、Play して、自分で閉じる。-Show で窓を見せる)。
# 結果は作ったプロジェクトの隣の bench.log (RM_BENCH_LOG。ほかのエディターの editor.log と取り合わない) の「計測:」の行。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\bench_play.ps1 [-Template game_x_3d/game_3d] [-Frames 300] [-View game|scene] [-Debug] [-Many 500] [-Config Release]
# -Template は <プラグイン>/<テンプレートの id> (作者は rm_engine)。例: physics/physics_3d、game_x_navigation/nav_3d
# -View は前に出すタブ: game (ゲームビュー。Play で見るもの) / scene (シーンビュー)
# -Debug はデバッグの窓も開いて、それを描く時間も計る
# -Edit は Play せずに、エディターのまま同じだけのコマを計る (シーンの設定をいじっている間のシーンビュー・ゲームビューの重さ)
# -Many N は大きなシーンを測る: シーンの最後の「絵を持つ物」(子の無い MeshRenderer / Sprite) を N 個に増やして格子に並べる
# -TerrainChunks N は広い地形を測る (地形の見本 game_x_terrain/terrain_3d と一緒に): 見本の .rmterrain を N x N 区画
#   (区画 1 つ = 64 マス。見本のマスは 2 m なので 16 で 2 km 四方) の、山と谷の起伏 (決まった式) に作り直し、地形の
#   真ん中を原点に置く。見本が草木を持っていれば、草木の濃さも決まった式で塗る (1 つ目の種類 = 林のまとまり、ほか = 一面)
# -Weather W は天候を変えて測る (3D の見本): シーンの設定「天候」を、天気のテンプレートと同じ値にする
#   (clear: 快晴 / rain: 雨 / downpour: どしゃぶり / storm: 嵐 (雷つき) / snow: 雪 / blizzard: 吹雪)。雪の 2 つは
#   シーンの設定「気候」の気温も -5 ℃ にする (つなぎ 天候 × 気候 があると、雨か雪かは気温で決まるため)。空がオフの
#   シーンは「地球の空」にする (天候の雲は地球の空に出る)。このエンジンにプラグイン 天候・気候 とそのつなぎが無ければ
#   入れる (エンジンの Plugins から %LOCALAPPDATA%\RM_Engine\Engines\<このエンジン>\Plugins へ写す: Hub で入れたのと同じ。
#   入れたままにする)
# -RainCloud は気候の地図に雨雲 (降る量 60) を塗る: x -60..60 m・z -100..20 m (見本のキャラクターのいる所) と、
#   z 200..320 m (遠くの雨の幕と空の雨雲)。-Weather と一緒に使える (-Weather なし: 晴れの天気に雨雲だけ)
# -Finish F は設定「仕上げ」を変えて測る (taa: TAA / blur: 動きのブレ / taablur: 両方 / velocity: 速度の絵を見る)
# -Game は窓を出さずに測る: エディターを開かず、同じように作ったプロジェクトを書き出し (--export: 窓なし)、書き出したゲームを
#   --bench で起動する (見えない窓で、垂直同期とフレームの上限なしに描く。Play のゲームビューと同じ AdvanceGame と描画)。
#   -Frames は 290 まで。-Size WxH でゲームの設定の画面の大きさ (DIP)・-RenderScale 50〜100 で 3D を描く細かさ (%)。結果は書き出したゲームの game.log の「計測:」の行
# -Project P は見本の代わりに、今あるプロジェクト (フォルダー) を写して測る (元のプロジェクトは触らない。Backup・Build・Screenshots・
#   Tools・Source のフォルダーは写さない)。-Many などのシーンの書き換えは写した方にする
# Hub の設定 (最近のプロジェクトの一覧) は、終わったら元に戻す (計るためのプロジェクトを残さない)
param([string]$Template = 'game_x_3d/game_3d', [int]$Frames = 300, [string]$Config = 'Release', [ValidateSet('scene', 'game')][string]$View = 'game', [switch]$Debug, [int]$Many = 0,
    [int]$TerrainChunks = 0, [ValidateSet('', 'clear', 'rain', 'downpour', 'storm', 'snow', 'blizzard')][string]$Weather = '', [switch]$RainCloud, [switch]$Edit,
    [ValidateSet('', 'taa', 'blur', 'taablur', 'velocity')][string]$Finish = '', [switch]$Game, [string]$Size = '', [ValidateRange(0, 100)][int]$RenderScale = 0, [switch]$Show, [string]$Project = '')

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$engine = Join-Path $root "build\bin\x64\$Config\RM_Engine.exe"
if (-not (Test-Path $engine)) { Write-Host "エンジンがありません (先に tools\build.ps1): $engine"; exit 1 }
$plugin, $id = $Template.Split('/')
if ($Project) { $id = Split-Path $Project -Leaf }
$dir = Join-Path ([IO.Path]::GetTempPath()) ("rm_bench_" + $id)
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
if ($Project) {
    # (robocopy の終了コードは 8 より小さければ写せた)
    robocopy $Project (Join-Path $dir 'Project') /E /XD Backup Build Screenshots Tools Source /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { Write-Host "プロジェクトを写せませんでした: $Project"; exit 1 }
} else {
    $p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', $plugin, $id, "`"$dir`"") -Wait -PassThru
    if ($p.ExitCode -ne 0) { Write-Host "見本から作れませんでした: $Template"; exit 1 }
}
if ($TerrainChunks -gt 0) {
    # 高さは 16 ビット (小さい桁が先) の base64 (docs/TERRAIN.md 4-2)。数が多いので C# で作る。
    Add-Type -TypeDefinition @'
using System;
public static class RmBenchTerrain {
    public static string Heights(int cx, int cz, int chunks, double cell, double low, double high) {
        int w = cx == chunks - 1 ? 65 : 64, d = cz == chunks - 1 ? 65 : 64;
        byte[] b = new byte[w * d * 2];
        for (int j = 0; j < d; ++j) {
            for (int i = 0; i < w; ++i) {
                double x = (cx * 64 + i) * cell, z = (cz * 64 + j) * cell;
                double h = 40 * Math.Sin(x / 180) * Math.Cos(z / 230) + 25 * Math.Sin(x / 67 + 1.3) * Math.Sin(z / 91)
                         + 8 * Math.Sin(x / 23) * Math.Cos(z / 29 + 0.7) + 2 * Math.Sin(x / 7.1) * Math.Sin(z / 6.3) + 0.5 * Math.Sin(x / 2.3 + z / 3.1);
                double t = Math.Min(1, Math.Max(0, (h - low) / (high - low)));
                int q = (int)Math.Round(t * 65535);
                int k = (j * w + i) * 2;
                b[k] = (byte)(q & 255);
                b[k + 1] = (byte)(q >> 8);
            }
        }
        return Convert.ToBase64String(b);
    }
    // 草木の濃さ (点ごとに種類の数だけ 8 ビット。docs/TERRAIN.md 段階 6): 1 つ目の種類は林のまとまり、ほかは一面に 5〜10 割。
    public static string Density(int cx, int cz, int chunks, double cell, int kinds) {
        int w = cx == chunks - 1 ? 65 : 64, d = cz == chunks - 1 ? 65 : 64;
        byte[] b = new byte[w * d * kinds];
        for (int j = 0; j < d; ++j) {
            for (int i = 0; i < w; ++i) {
                double x = (cx * 64 + i) * cell, z = (cz * 64 + j) * cell;
                double patch = 0.5 + 0.5 * Math.Sin(x / 37 + 1.3) * Math.Sin(z / 29 + 0.7);
                double wood = Math.Min(1, Math.Max(0, (patch - 0.45) * 2.2));
                double field = 0.75 + 0.25 * Math.Sin(x / 41) * Math.Cos(z / 53);
                for (int k = 0; k < kinds; ++k) b[(j * w + i) * kinds + k] = (byte)Math.Round((k == 0 ? wood : field) * 255);
            }
        }
        return Convert.ToBase64String(b);
    }
}
'@
    $file = Get-ChildItem (Join-Path $dir 'Project\Assets') -Recurse -Filter '*.rmterrain' | Select-Object -First 1
    $terrain = [IO.File]::ReadAllText($file.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
    $terrain.chunksX = $TerrainChunks
    $terrain.chunksZ = $TerrainChunks
    $kinds = @($terrain.foliage | Where-Object { $_ } | ForEach-Object { [int]$_.id })
    # 区画は 1 つずつのファイル (形式 2。docs/TERRAIN.md 段階 10: <ファイル>~/x_z.rmchunk)。見出しの stamps は空 (どの区画も
    # 読む)。前は区画を見出しの中に入れていたので、128 x 128 区画では JSON が大きすぎて書けなかった (2026-12-14)
    $parts = $file.FullName + '~'
    if (Test-Path $parts) { Remove-Item $parts -Recurse -Force }
    New-Item -ItemType Directory -Force $parts | Out-Null
    $foliage = '[' + ($kinds -join ',') + ']'
    $utf8 = [Text.UTF8Encoding]::new($false)
    for ($cz = 0; $cz -lt $TerrainChunks; $cz++) {
        for ($cx = 0; $cx -lt $TerrainChunks; $cx++) {
            $heights = [RmBenchTerrain]::Heights($cx, $cz, $TerrainChunks, $terrain.cell, $terrain.low, $terrain.high)
            $more = ''
            if ($kinds.Count -gt 0) {
                $density = [RmBenchTerrain]::Density($cx, $cz, $TerrainChunks, $terrain.cell, $kinds.Count)
                $more = ",`"foliage`":$foliage,`"density`":`"$density`""
            }
            $json = "{`"kind`":`"rm_engine.terrain_chunk`",`"format`":1,`"chunk`":{`"x`":$cx,`"z`":$cz,`"heights`":`"$heights`"$more}}"
            [IO.File]::WriteAllText((Join-Path $parts "${cx}_${cz}.rmchunk"), $json, $utf8)
        }
    }
    $terrain.format = 2
    $terrain.chunks = @()
    $terrain | Add-Member -NotePropertyName stamps -NotePropertyValue '' -Force
    [IO.File]::WriteAllText($file.FullName, ($terrain | ConvertTo-Json -Depth 8), $utf8)
    $half = $TerrainChunks * 64 * [double]$terrain.cell / 2
    foreach ($sf in Get-ChildItem (Join-Path $dir 'Project\Assets') -Recurse -Filter '*.rmscene') {
        $scene = [IO.File]::ReadAllText($sf.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
        foreach ($e in $scene.entities) {
            if (-not ($e.components | Where-Object { $_.type -match 'TerrainRenderer$' })) { continue }
            foreach ($c in $e.components) {
                if ($c.type -match 'Transform$') { $c.data.position = @(-$half, 0, -$half) }
            }
        }
        [IO.File]::WriteAllText($sf.FullName, ($scene | ConvertTo-Json -Depth 32), [Text.UTF8Encoding]::new($false))
    }
    Write-Host "$($file.Name): $TerrainChunks x $TerrainChunks 区画 ($($half * 2) m 四方)"
}
if ($Many -gt 1) {
    # 見本のシーンの最後の「絵を持つ物」を複製する (ID は nextId から。部品はそのまま、場所だけずらす)
    foreach ($file in Get-ChildItem (Join-Path $dir 'Project\Assets') -Recurse -Filter '*.rmscene') {
        $scene = [IO.File]::ReadAllText($file.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
        $parents = @($scene.entities | ForEach-Object { $_.parent })
        $src = @($scene.entities | Where-Object {
                $e = $_
                ($parents -notcontains $e.id) -and ($e.components | Where-Object { $_.type -match 'MeshRenderer$|::Sprite$' })
            }) | Select-Object -Last 1
        if (-not $src) { continue }
        $side = [Math]::Ceiling([Math]::Sqrt($Many))
        $list = [Collections.ArrayList]::new(@($scene.entities))
        for ($i = 1; $i -lt $Many; $i++) {
            $copy = $src | ConvertTo-Json -Depth 32 | ConvertFrom-Json
            $copy.id = [int]$scene.nextId
            $scene.nextId = [int]$scene.nextId + 1
            $copy.name = "$($src.name) $i"
            $x = ($i % $side) - [Math]::Floor($side / 2)
            $y = [Math]::Floor($i / $side)
            foreach ($c in $copy.components) {
                if ($c.type -match 'Transform2?D?$' -and $c.data.position) {
                    $c.data.position[0] = [double]$c.data.position[0] + $x * 1.5
                    if ($c.data.position.Count -ge 3) { $c.data.position[2] = [double]$c.data.position[2] + $y * 1.5 }
                    else { $c.data.position[1] = [double]$c.data.position[1] + $y * 1.5 }
                }
            }
            [void]$list.Add($copy)
        }
        $scene.entities = $list.ToArray()
        [IO.File]::WriteAllText($file.FullName, ($scene | ConvertTo-Json -Depth 32), [Text.UTF8Encoding]::new($false))
        Write-Host "$($file.Name): 「$($src.name)」を $Many 個に"
    }
}
if ($Weather -or $RainCloud) {
    # このエンジンの入っているプラグインの置き場 (editor/app/EngineKey.cpp と同じ名前: exe のフォルダーの FNV-1a 64)。
    Add-Type -TypeDefinition @'
using System;
public static class RmBenchEngineKey {
    public static string Of(string dir) {
        string full = dir.Replace('/', '\\').TrimEnd('\\').ToLowerInvariant();
        ulong h = 1469598103934665603UL;
        foreach (char ch in full) { h ^= (ushort)ch; h = unchecked(h * 1099511628211UL); }
        string last = System.IO.Path.GetFileName(full), name = "";
        foreach (char ch in last) {
            if (name.Length >= 24) break;
            if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') name += ch;
        }
        if (name.Length == 0) name = "engine";
        return name + "-" + h.ToString("x16");
    }
}
'@
    $exeDir = Split-Path $engine -Parent
    $installed = Join-Path $env:LOCALAPPDATA ('RM_Engine\Engines\' + [RmBenchEngineKey]::Of($exeDir) + '\Plugins\rm_engine')
    foreach ($name in @('weather', 'weather_x_physics', 'climate', 'climate_x_3d', 'weather_x_climate')) {
        $to = Join-Path $installed $name
        $from = Join-Path $exeDir "Plugins\rm_engine\$name"
        if ((Test-Path $from) -and -not (Test-Path $to)) {
            New-Item -ItemType Directory -Force $installed | Out-Null
            Copy-Item $from $to -Recurse
            Write-Host "プラグインを入れました: $name"
        }
    }
    # (雲の量, 降水量, 雪にする, 霧の量, 雷, 風の強さ): Weather.cpp の ApplyPreset と同じ値
    $looks = @{
        ''       = @(20, 0, $false, 0, $false, 2)
        clear    = @(0, 0, $false, 0, $false, 1)
        rain     = @(90, 50, $false, 10, $false, 4)
        downpour = @(100, 80, $false, 25, $false, 7)
        storm    = @(100, 100, $false, 40, $true, 22)
        snow     = @(85, 50, $true, 10, $false, 2)
        blizzard = @(100, 100, $true, 50, $false, 18)
    }
    $l = $looks[$Weather]
    $cold = $l[2]
    foreach ($sf in Get-ChildItem (Join-Path $dir 'Project\Assets') -Recurse -Filter '*.rmscene') {
        $scene = [IO.File]::ReadAllText($sf.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
        $list = [Collections.ArrayList]::new()
        if ($scene.PSObject.Properties['settings']) {
            foreach ($s in $scene.settings) {
                if ($s.type -notin @('rm::weather::Weather', 'rm::climate::ClimateSettings', 'rm::climate::ClimateMap')) { [void]$list.Add($s) }
            }
        }
        if (-not ($list | Where-Object { $_.type -eq 'rm::game_x_3d::Sky' -and $_.data.kind -ne 'None' })) {
            $list = [Collections.ArrayList]::new(@($list | Where-Object { $_.type -ne 'rm::game_x_3d::Sky' }))
            [void]$list.Add([pscustomobject]@{ type = 'rm::game_x_3d::Sky'; data = [ordered]@{ kind = 'Earth'; hour = 12; sunHeight = 60; driveLight = $true } })
        }
        [void]$list.Add([pscustomobject]@{ type = 'rm::weather::Weather'; data = [ordered]@{
                    cloudAmount = $l[0]; precipitation = $l[1]; snowing = $l[2]; snowDepthCm = 10; snowSpeedCm = 20; snowFromStart = $true
                    fogAmount = $l[3]; lightning = $l[4]; windDirection = 30; windStrength = $l[5] } })
        [void]$list.Add([pscustomobject]@{ type = 'rm::climate::ClimateSettings'; data = [ordered]@{
                    temperature = $(if ($cold) { -5 } else { 15 }); humidity = 50; lapse = 0.6; baseHeight = 0 } })
        if ($RainCloud) {
            # (1 マス 4 m。値は降る量 + 1)
            [void]$list.Add([pscustomobject]@{ type = 'rm::climate::ClimateMap'; data = [ordered]@{
                        border = 8; cellSize = 4; rainX = -15; rainZ = -25; rainWidth = 30; rainDepth = 105; rainCells = '61*900,0*1350,61*900' } })
        }
        $scene | Add-Member -NotePropertyName settings -NotePropertyValue $list.ToArray() -Force
        [IO.File]::WriteAllText($sf.FullName, ($scene | ConvertTo-Json -Depth 32), [Text.UTF8Encoding]::new($false))
        Write-Host "$($sf.Name): 天候 $(if ($Weather) { $Weather } else { '(晴れ)' })$(if ($RainCloud) { ' + 雨雲' })"
    }
}
if ($Finish) {
    # シーンの設定「仕上げ」を変える (docs/POST_EFFECTS.md 14 章): taa: ギザギザ取りを TAA / blur: 動きのブレ (物ごと・カメラ) /
    # taablur: 両方 / velocity: 速度の絵だけ (確かめ用の表示)
    foreach ($sf in Get-ChildItem (Join-Path $dir 'Project\Assets') -Recurse -Filter '*.rmscene') {
        $scene = [IO.File]::ReadAllText($sf.FullName, [Text.Encoding]::UTF8) | ConvertFrom-Json
        $list = [Collections.ArrayList]::new()
        if ($scene.PSObject.Properties['settings']) { foreach ($s in $scene.settings) { [void]$list.Add($s) } }
        $f = $list | Where-Object { $_.type -eq 'rm::game_x_3d::Finish' } | Select-Object -First 1
        if (-not $f) {
            $f = [pscustomobject]@{ type = 'rm::game_x_3d::Finish'; data = [pscustomobject]@{} }
            [void]$list.Add($f)
        }
        if ($Finish -in @('taa', 'taablur')) { $f.data | Add-Member -NotePropertyName antiAlias -NotePropertyValue 'Taa' -Force }
        if ($Finish -in @('blur', 'taablur')) {
            $f.data | Add-Member -NotePropertyName motionBlur -NotePropertyValue ([ordered]@{ enabled = $true; strength = 0.5; maxLength = 4; cameraMotion = $true }) -Force
        }
        if ($Finish -eq 'velocity') { $f.data | Add-Member -NotePropertyName showVelocity -NotePropertyValue $true -Force }
        $scene | Add-Member -NotePropertyName settings -NotePropertyValue $list.ToArray() -Force
        [IO.File]::WriteAllText($sf.FullName, ($scene | ConvertTo-Json -Depth 32), [Text.UTF8Encoding]::new($false))
        Write-Host "$($sf.Name): 仕上げ $Finish"
    }
}
$project = @(Get-ChildItem (Join-Path $dir 'Project') -Filter *.rmpf)[0].FullName
# 計るエディター・ゲームは音を出さない (音を混ぜる仕事はそのまま。装置へ出す音量だけ 0: plugins の audio の AudioEngine)
$env:RM_BENCH_MUTE = '1'
if ($Game -or $Project) {
    if ($Size) {
        # ゲームの設定の「画面」の幅と高さ (DIP。窓の中のピクセルは、モニターの拡大率を掛けたもの: game.log の「窓の中」)
        $w, $h = $Size.Split('x')
        $pf = [IO.File]::ReadAllText($project, [Text.Encoding]::UTF8) | ConvertFrom-Json
        foreach ($sd in $pf.softwareData) {
            if ($sd.software -ne 'game') { continue }
            if (-not $sd.data.PSObject.Properties['settings']) { $sd.data | Add-Member -NotePropertyName settings -NotePropertyValue ([pscustomobject]@{}) }
            $sd.data.settings | Add-Member -NotePropertyName display -NotePropertyValue ([pscustomobject]@{ width = [int]$w; height = [int]$h }) -Force
        }
        [IO.File]::WriteAllText($project, ($pf | ConvertTo-Json -Depth 32), [Text.UTF8Encoding]::new($false))
    }
    if ($RenderScale -gt 0) {
        # ゲームの設定の「画質」の「描く細かさ (3D)」
        $pf = [IO.File]::ReadAllText($project, [Text.Encoding]::UTF8) | ConvertFrom-Json
        foreach ($sd in $pf.softwareData) {
            if ($sd.software -ne 'game') { continue }
            if (-not $sd.data.PSObject.Properties['settings']) { $sd.data | Add-Member -NotePropertyName settings -NotePropertyValue ([pscustomobject]@{}) }
            if (-not $sd.data.settings.PSObject.Properties['graphics']) { $sd.data.settings | Add-Member -NotePropertyName graphics -NotePropertyValue ([pscustomobject]@{}) }
            $sd.data.settings.graphics | Add-Member -NotePropertyName renderScale -NotePropertyValue $RenderScale -Force
        }
        [IO.File]::WriteAllText($project, ($pf | ConvertTo-Json -Depth 32), [Text.UTF8Encoding]::new($false))
    }
    $out = Join-Path $dir 'Export'
    $env:RM_BENCH_LOG = Join-Path $dir 'export.log'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$project`"", "`"$out`"") -PassThru
    Remove-Item Env:RM_BENCH_LOG
    if (-not $p.WaitForExit(1800000)) { $p.Kill(); Write-Host '書き出しが 30 分で終わりませんでした'; exit 1 }
    if ($p.ExitCode -ne 0) { Write-Host "書き出せませんでした (終了コード $($p.ExitCode))。$dir\export.log を見てください"; exit 1 }
    if (-not $Game) {
        # (-Project: 書き出しが、プロジェクトの使うプラグインでまだ入っていない物を入れた。エディターで開ける)
        Remove-Item $out -Recurse -Force
    }
}
if ($Game) {
    $out = Join-Path $dir 'Export'
    $exe = @(Get-ChildItem $out -Filter *.exe)[0]
    $p = Start-Process -FilePath $exe.FullName -ArgumentList @('--bench', [Math]::Min($Frames, 290)) -PassThru
    if (-not $p.WaitForExit(300000)) { $p.Kill(); Write-Host 'ゲームが 5 分で終わりませんでした'; exit 1 }
    Get-Content (Join-Path $out 'game.log') -Encoding UTF8 | Where-Object { $_ -match '計測:|ERROR|WARN' }
    exit $p.ExitCode
}
$hub = Join-Path $env:APPDATA 'RM_Engine\hub.json'
$hubBackup = Join-Path ([IO.Path]::GetTempPath()) 'rm_bench_hub.json'
# (途中で止めても (Ctrl+C) 戻すように finally で。もともと hub.json が無い PC では、終わったら消す)
$hadHub = Test-Path $hub
if ($hadHub) { Copy-Item $hub $hubBackup -Force }
$done = $false
try {
    $env:RM_BENCH_PLAY = "$Frames"
    $env:RM_BENCH_VIEW = $View
    if ($Debug) { $env:RM_BENCH_DEBUG = '1' }
    if ($Edit) { $env:RM_BENCH_EDIT = '1' }
    $env:RM_BENCH_HIDDEN = $(if ($Show) { '' } else { '1' })
    $benchLog = Join-Path $dir 'bench.log'
    $env:RM_BENCH_LOG = $benchLog
    $p = Start-Process -FilePath $engine -ArgumentList @('--project', "`"$project`"") -PassThru
    Remove-Item Env:RM_BENCH_PLAY
    Remove-Item Env:RM_BENCH_VIEW
    if ($Debug) { Remove-Item Env:RM_BENCH_DEBUG }
    if ($Edit) { Remove-Item Env:RM_BENCH_EDIT }
    Remove-Item Env:RM_BENCH_HIDDEN -ErrorAction SilentlyContinue
    Remove-Item Env:RM_BENCH_LOG -ErrorAction SilentlyContinue
    $done = $p.WaitForExit(180000)
    if (-not $done) { $p.Kill(); $p.WaitForExit(10000) | Out-Null }
} finally {
    if ($hadHub) {
        if (Test-Path $hubBackup) { Copy-Item $hubBackup $hub -Force; Remove-Item $hubBackup }
    } elseif (Test-Path $hub) {
        Remove-Item $hub
    }
}
if (-not $done) { Write-Host '3 分で終わらなかったので止めました'; exit 1 }
Get-Content $benchLog -Encoding UTF8 | Where-Object { $_ -match '計測:|Play|ERROR|WARN' }
exit 0
