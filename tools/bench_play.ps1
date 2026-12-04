# エディターで見本のプロジェクトを Play して、1 コマの時間の内訳 (プロファイラ) を測る。画面を見なくてよい
# (エディターの窓が開いて、Play して、自分で閉じる)。結果は %LOCALAPPDATA%\RM_Engine\Logs\editor.log の「計測:」の行。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\bench_play.ps1 [-Template game_x_3d/game_3d] [-Frames 300] [-View game|scene] [-Debug] [-Many 500] [-Config Release]
# -Template は <プラグイン>/<テンプレートの id> (作者は rm_engine)。例: physics/physics_3d、game_x_navigation/nav_3d
# -View は前に出すタブ: game (ゲームビュー。Play で見るもの) / scene (シーンビュー)
# -Debug はデバッグの窓も開いて、それを描く時間も計る
# -Many N は大きなシーンを測る: シーンの最後の「絵を持つ物」(子の無い MeshRenderer / Sprite) を N 個に増やして格子に並べる
# -TerrainChunks N は広い地形を測る (地形の見本 game_x_terrain/terrain_3d と一緒に): 見本の .rmterrain を N x N 区画
#   (区画 1 つ = 64 マス。見本のマスは 2 m なので 16 で 2 km 四方) の、山と谷の起伏 (決まった式) に作り直し、地形の
#   真ん中を原点に置く。見本が草木を持っていれば、草木の濃さも決まった式で塗る (1 つ目の種類 = 林のまとまり、ほか = 一面)
# Hub の設定 (最近のプロジェクトの一覧) は、終わったら元に戻す (計るためのプロジェクトを残さない)
param([string]$Template = 'game_x_3d/game_3d', [int]$Frames = 300, [string]$Config = 'Release', [ValidateSet('scene', 'game')][string]$View = 'game', [switch]$Debug, [int]$Many = 0,
    [int]$TerrainChunks = 0)

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$engine = Join-Path $root "build\bin\x64\$Config\RM_Engine.exe"
if (-not (Test-Path $engine)) { Write-Host "エンジンがありません (先に tools\build.ps1): $engine"; exit 1 }
$plugin, $id = $Template.Split('/')
$dir = Join-Path ([IO.Path]::GetTempPath()) ("rm_bench_" + $id)
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', $plugin, $id, "`"$dir`"") -Wait -PassThru
if ($p.ExitCode -ne 0) { Write-Host "見本から作れませんでした: $Template"; exit 1 }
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
    $chunks = [Collections.ArrayList]::new()
    for ($cz = 0; $cz -lt $TerrainChunks; $cz++) {
        for ($cx = 0; $cx -lt $TerrainChunks; $cx++) {
            $c = [ordered]@{ x = $cx; z = $cz; heights = [RmBenchTerrain]::Heights($cx, $cz, $TerrainChunks, $terrain.cell, $terrain.low, $terrain.high) }
            if ($kinds.Count -gt 0) {
                $c.foliage = $kinds
                $c.density = [RmBenchTerrain]::Density($cx, $cz, $TerrainChunks, $terrain.cell, $kinds.Count)
            }
            [void]$chunks.Add([pscustomobject]$c)
        }
    }
    $terrain.chunks = $chunks.ToArray()
    [IO.File]::WriteAllText($file.FullName, ($terrain | ConvertTo-Json -Depth 8), [Text.UTF8Encoding]::new($false))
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
$project = Join-Path $dir 'Project\Project.rmpf'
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
    $p = Start-Process -FilePath $engine -ArgumentList @('--project', "`"$project`"") -PassThru
    Remove-Item Env:RM_BENCH_PLAY
    Remove-Item Env:RM_BENCH_VIEW
    if ($Debug) { Remove-Item Env:RM_BENCH_DEBUG }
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
$log = Join-Path $env:LOCALAPPDATA 'RM_Engine\Logs\editor.log'
Get-Content $log -Encoding UTF8 | Where-Object { $_ -match '計測:|Play|ERROR|WARN' }
exit 0
