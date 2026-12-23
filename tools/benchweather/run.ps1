# 天候の重さの計測 (tests/BenchWeather.cpp。docs/FIX_LIST.md 1) を窓を出さずに走らせる。先に Release をビルドしておく
# (tools\build.ps1 -Config Release)。GPU が要る。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\benchweather\run.ps1 [-Counts 500,1000,2000] [-Frames 90] [-Size 1920x1080]
#       [-Skies none,rain,snow,blizzard,climate] [-Cameras move,still,pair] [-Linear] [-Balls] [-Image <フォルダ>] [-Drop surface,solids,extras,shapes]
#   -Balls:  物を細かい球 (三角形 3072 個: モデルの代わり) にする (既定は箱)
#   -Linear: シーンビューの 0.0.188 までの「id から置き場所」(一覧を頭から探す) をまねる
#   -Image:  各場合の最後のフレームの絵を .ppm に書く (直す前後の絵の比較)
#   -Drop:   天候が出した物を外して描く (切り分け。surface: 面の濡れと雪 / solids: 積もった雪の層 / extras: 降る粒など / shapes: 当たる形)
#   -Wet:    これだけを計る: 濡れた地面の覚え (docs/FIX_LIST.md 6) のあり・なしを交互に (ほかの引数は使わない)
param([string]$Counts = '500,1000,2000', [int]$Frames = 90, [string]$Size = '1920x1080', [string]$Skies = '', [string]$Cameras = '',
      [switch]$Linear, [switch]$Balls, [string]$Image = '', [string]$Drop = '', [switch]$Wet, [ValidateSet('Debug', 'Release')][string]$Config = 'Release')

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$tests = Join-Path $root "build\bin\x64\$Config\RMTests.exe"
if (-not (Test-Path $tests)) {
    Write-Host "RMTests.exe がありません ($tests)。先に tools\build.ps1 -Config $Config"
    exit 3
}
$env:RM_BENCH_WEATHER = '1'
$env:RM_BENCH_COUNTS = $Counts
$env:RM_BENCH_FRAMES = "$Frames"
$env:RM_BENCH_SIZE = $Size
$env:RM_BENCH_SKIES = $Skies
$env:RM_BENCH_CAMERAS = $Cameras
$env:RM_BENCH_LOOKUP = $(if ($Linear) { 'linear' } else { '' })
$env:RM_BENCH_MESH = $(if ($Balls) { 'ball' } else { '' })
$env:RM_BENCH_DROP = $Drop
$env:RM_BENCH_WET = $(if ($Wet) { '1' } else { '' })
if ($Image) {
    New-Item -ItemType Directory -Force $Image | Out-Null
    $env:RM_BENCH_IMAGE = (Resolve-Path $Image).Path
} else {
    $env:RM_BENCH_IMAGE = ''
}
& $tests $(if ($Wet) { 'Bench_Wet' } else { 'Bench_Weather' })
exit $LASTEXITCODE
