# エディターの画面を、窓を出さずに PNG に撮る (見た目と操作を確かめるため。src/editor/shell/ScreenBench.h)。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\shoot_editor.ps1 -Project <.rmpf> -Steps <手順のファイル> [-Config Release] [-Seconds 60]
# 手順は 1 行に 1 つ: wait 秒 / click x y / right x y / move x y / drag x y x2 y2 / key C / shoot <PNG のパス> / tool (後はゲームの設定などの窓に) / main。
# 絵が動き続ける画面 (エフェクトの試し見) で終わると、自分で閉じられず -Seconds で止まる (終了コード 1。絵は撮れている)。
# ★ プロジェクトの配置などは書き換わるので、写しを渡す。音は鳴らさない。Hub の設定は終わったら元に戻す。
param([Parameter(Mandatory)][string]$Project, [Parameter(Mandatory)][string]$Steps, [string]$Config = 'Release', [int]$Seconds = 60)

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$engine = Join-Path $root "build\bin\x64\$Config\RM_Engine.exe"
if (-not (Test-Path $engine)) { Write-Host "エンジンがありません (先に tools\build.ps1): $engine"; exit 1 }
$hub = Join-Path $env:APPDATA 'RM_Engine\hub.json'
$hubBackup = Join-Path ([IO.Path]::GetTempPath()) "rm_shoot_hub_$PID.json"
$hadHub = Test-Path $hub
if ($hadHub) { Copy-Item $hub $hubBackup -Force }
$done = $false
try {
    $env:RM_BENCH_MUTE = '1'
    $env:RM_BENCH_HIDDEN = '1'
    $env:RM_BENCH_SCREEN = (Resolve-Path $Steps).Path
    $p = Start-Process -FilePath $engine -ArgumentList @('--project', "`"$((Resolve-Path $Project).Path)`"") -PassThru
    $done = $p.WaitForExit($Seconds * 1000)
    if (-not $done) { $p.Kill(); $p.WaitForExit(10000) | Out-Null }
} finally {
    Remove-Item Env:RM_BENCH_MUTE, Env:RM_BENCH_HIDDEN, Env:RM_BENCH_SCREEN -ErrorAction SilentlyContinue
    if ($hadHub) {
        if (Test-Path $hubBackup) { Copy-Item $hubBackup $hub -Force; Remove-Item $hubBackup }
    } elseif (Test-Path $hub) {
        Remove-Item $hub
    }
}
if (-not $done) { Write-Host "$Seconds 秒で終わらなかったので止めました"; exit 1 }
if ($p.ExitCode -ne 0) { Write-Host "エディターが落ちました (終了コード $($p.ExitCode))"; exit 1 }
exit 0
