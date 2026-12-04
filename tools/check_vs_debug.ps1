# 本物の Visual Studio 2022 でデバッグの道具を確かめる (docs/DEBUGGING.md。数分かかり、Visual Studio と
# エディターとゲームの窓が開く。画面は押さない)。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\check_vs_debug.ps1 [-Config Release]
# テンプレート「ゲーム」でプロジェクトを作り (見本のスクリプト ArrowMover を付けた Player を置く)、書き出してから、
# RMTests.exe VsReal_ (tests/TestVsReal.cpp) を走らせる。終了コード 0 = 全部通った。
# hub.json (最近開いたプロジェクト) は控えて、終わったら戻す。
param([ValidateSet('Debug', 'Release')][string]$Config = 'Release')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$bin = Join-Path $root "build\bin\x64\$Config"
$engine = Join-Path $bin 'RM_Engine.exe'
$tests = Join-Path $bin 'RMTests.exe'
if (-not (Test-Path $engine) -or -not (Test-Path $tests)) { Write-Host "check_vs_debug: 先に tools\build.ps1 -Config $Config"; exit 2 }
# (作業フォルダの名前にこのリポジトリの場所の印を付ける: worktree を並べて同時に走らせても、互いのフォルダを消さない。
# 印は場所で決まるので、走らせるたびに増えない - tests/Test.h の rmtest::TempPath と同じ考え)
$mark = ([BitConverter]::ToString([Security.Cryptography.MD5]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($root.ToLowerInvariant()))) -replace '-', '').Substring(0, 8).ToLowerInvariant()
$work = Join-Path $env:TEMP "rm_vs_check_$mark"
$log = Join-Path $env:LOCALAPPDATA 'RM_Engine\Logs\editor.log'
$hub = Join-Path $env:APPDATA 'RM_Engine\hub.json'
$hubCopy = Join-Path $env:TEMP "rm_vs_check_hub_$mark.json"
$utf8 = New-Object System.Text.UTF8Encoding $false
# (もともと hub.json が無い PC では、終わったら消す: 確かめ用のプロジェクトを「最近のプロジェクト」に残さない)
$hadHub = Test-Path $hub
if ($hadHub) { Copy-Item $hub $hubCopy -Force }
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

$code = 1
try {
    if (Test-Path $work) { Remove-Item -Recurse -Force $work }
    $p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', 'game_production', 'game', "`"$work`"") -PassThru | Wait-Limited -Seconds 1800
    $project = Join-Path $work 'Project'
    $rmpf = Join-Path $project 'Project.rmpf'
    if ($p.ExitCode -ne 0 -or -not (Test-Path $rmpf)) { Write-Host "NG  プロジェクトを作れませんでした。$log を見てください"; exit 1 }
    # (tools\check_export.ps1 の game_scripts と同じシーン: ArrowMover を付けた Player)
    $guid = [Guid]::NewGuid().ToString('N')
    $scenes = Join-Path $project 'Assets\Scenes'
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
    $game = Join-Path $work 'Game'
    $p = Start-Process -FilePath $engine -ArgumentList @('--export', "`"$rmpf`"", "`"$game`"") -PassThru | Wait-Limited -Seconds 1800
    if ($p.ExitCode -ne 0) { Write-Host "NG  書き出せませんでした。$log を見てください"; exit 1 }

    $env:RM_VS_PROJECT = $project
    $env:RM_VS_GAME = $game
    $env:RM_VS_ENGINE = $bin
    $only = if ($env:RM_VS_ONLY) { $env:RM_VS_ONLY } else { 'VsReal_' }
    & $tests $only
    $code = $LASTEXITCODE
} finally {
    if ($hadHub) {
        if (Test-Path $hubCopy) { Copy-Item $hubCopy $hub -Force; Remove-Item $hubCopy }
    } elseif (Test-Path $hub) {
        Remove-Item $hub
    }
}
exit $code
