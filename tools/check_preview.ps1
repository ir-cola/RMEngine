# アセットのプレビューの画面を、窓を出さずに PNG に撮る (見た目を確かめるため。src/editor/shell/PreviewBench.h)。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\check_preview.ps1 -Files <フォルダー> [-Out <フォルダー>] [-Config Release]
# -Files の中のファイルを、見本のプロジェクト (3D のゲーム) の Assets/Preview に写し、エディターを見えない窓で開いて、Assets の
# ファイルを 1 つずつ選んで撮る。音は鳴らさない (RM_BENCH_MUTE)。Hub の設定は終わったら元に戻す。
param([Parameter(Mandatory)][string]$Files, [string]$Out = '', [string]$Config = 'Release', [string]$Template = 'game_x_3d/game_3d', [int]$Seconds = 100)

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$engine = Join-Path $root "build\bin\x64\$Config\RM_Engine.exe"
if (-not (Test-Path $engine)) { Write-Host "エンジンがありません (先に tools\build.ps1): $engine"; exit 1 }
$plugin, $id = $Template.Split('/')
$dir = Join-Path ([IO.Path]::GetTempPath()) 'rm_preview_check'
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
if (-not $Out) { $Out = Join-Path $dir 'shots' }
New-Item -ItemType Directory -Force $dir, $Out | Out-Null
$env:RM_BENCH_MUTE = '1'
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', $plugin, $id, "`"$dir\p`"") -Wait -PassThru
if ($p.ExitCode -ne 0) { Write-Host "見本から作れませんでした: $Template"; exit 1 }
$project = (Get-ChildItem "$dir\p" -Recurse -Filter '*.rmpf' | Select-Object -First 1).FullName
Copy-Item $Files (Join-Path (Split-Path $project) 'Assets\Preview') -Recurse
$hub = Join-Path $env:APPDATA 'RM_Engine\hub.json'
$hubBackup = Join-Path ([IO.Path]::GetTempPath()) 'rm_preview_check_hub.json'
$hadHub = Test-Path $hub
if ($hadHub) { Copy-Item $hub $hubBackup -Force }
$log = Join-Path $dir 'preview.log'
$done = $false
try {
    $env:RM_BENCH_HIDDEN = '1'
    $env:RM_BENCH_LOG = $log
    $env:RM_BENCH_PREVIEW = (Resolve-Path $Out).Path
    $p = Start-Process -FilePath $engine -ArgumentList @('--project', "`"$project`"") -PassThru
    $done = $p.WaitForExit($Seconds * 1000)
    if (-not $done) { $p.Kill(); $p.WaitForExit(10000) | Out-Null }
} finally {
    Remove-Item Env:RM_BENCH_HIDDEN, Env:RM_BENCH_LOG, Env:RM_BENCH_PREVIEW -ErrorAction SilentlyContinue
    if ($hadHub) {
        if (Test-Path $hubBackup) { Copy-Item $hubBackup $hub -Force; Remove-Item $hubBackup }
    } elseif (Test-Path $hub) {
        Remove-Item $hub
    }
}
Get-Content $log -Encoding UTF8 | Where-Object { $_ -match 'プレビュー|ERROR|WARN' }
if (-not $done) { Write-Host "$Seconds 秒で終わらなかったので止めました"; exit 1 }
if ($p.ExitCode -ne 0) { Write-Host "エディターが落ちました (終了コード $($p.ExitCode))"; exit 1 }
Write-Host "画面: $Out"
exit 0
