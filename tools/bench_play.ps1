# エディターで見本のプロジェクトを Play して、1 コマの時間の内訳 (プロファイラ) を測る。画面を見なくてよい
# (エディターの窓が開いて、Play して、自分で閉じる)。結果は %LOCALAPPDATA%\RM_Engine\Logs\editor.log の「計測:」の行。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\bench_play.ps1 [-Template game_x_3d/game_3d] [-Frames 300] [-View game|scene] [-Config Release]
# -Template は <プラグイン>/<テンプレートの id> (作者は rm_engine)。例: physics/physics_3d、game_x_navigation/nav_3d
# -View は前に出すタブ: game (ゲームビュー。Play で見るもの) / scene (シーンビュー)
param([string]$Template = 'game_x_3d/game_3d', [int]$Frames = 300, [string]$Config = 'Release', [ValidateSet('scene', 'game')][string]$View = 'game')

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$engine = Join-Path $root "build\bin\x64\$Config\RM_Engine.exe"
if (-not (Test-Path $engine)) { Write-Host "エンジンがありません (先に tools\build.ps1): $engine"; exit 1 }
$plugin, $id = $Template.Split('/')
$dir = Join-Path ([IO.Path]::GetTempPath()) ("rm_bench_" + $id)
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
$p = Start-Process -FilePath $engine -ArgumentList @('--new-from-template', 'rm_engine', $plugin, $id, "`"$dir`"") -Wait -PassThru
if ($p.ExitCode -ne 0) { Write-Host "見本から作れませんでした: $Template"; exit 1 }
$project = Join-Path $dir 'Project\Project.rmpf'
$env:RM_BENCH_PLAY = "$Frames"
$env:RM_BENCH_VIEW = $View
$p = Start-Process -FilePath $engine -ArgumentList @('--project', "`"$project`"") -PassThru
Remove-Item Env:RM_BENCH_PLAY
Remove-Item Env:RM_BENCH_VIEW
if (-not $p.WaitForExit(180000)) { $p.Kill(); Write-Host '3 分で終わらなかったので止めました'; exit 1 }
$log = Join-Path $env:LOCALAPPDATA 'RM_Engine\Logs\editor.log'
Get-Content $log -Encoding UTF8 | Where-Object { $_ -match '計測:|Play|ERROR|WARN' }
exit 0
