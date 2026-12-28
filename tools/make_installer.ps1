# インストーラーと、GitHub の Releases に置く物を作る (docs/PLUGIN_DISTRIBUTION.md 8-d)。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\make_installer.ps1 [-SkipBuild] [-BaseUrl <場所>] [-Out <フォルダー>]
#
#   -SkipBuild  make_release.ps1 を走らせず、今ある build\release\RMEngine-<版>\ を使う
#   -BaseUrl    本体を落とす場所 (最後は /)。既定は下の $repo の最新の Release。試すときだけ変える
#   -Out        出す先 (既定: build\release\installer)
#
# できる物:
#   itch.io\RMEngine-Setup.exe        itch.io に置く (場所が変わらない限り、版が上がっても作り直さなくてよい)
#   github\RMEngine-<版>.7z・latest.ini   GitHub の Release に 2 つとも付ける
# 要る物: Inno Setup 6.7 以降 (winget install JRSoftware.InnoSetup)。どこへも送らない (送るのは人がする)。
param([switch]$SkipBuild, [string]$BaseUrl = '', [string]$Out = '')

$ErrorActionPreference = 'Stop'
$repo = 'ir-cola/RMEngine-releases'   # 配布専用の公開リポジトリ (README だけ。コードは置かない)
if (-not $BaseUrl) { $BaseUrl = "https://github.com/$repo/releases/latest/download/" }
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $Out) { $Out = Join-Path $root 'build\release\installer' }
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
    Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 がありません (winget install JRSoftware.InnoSetup)' }

if (-not $SkipBuild) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'make_release.ps1') | Out-Host
    if ($LASTEXITCODE -ne 0) { exit 1 }
}
$versionText = [IO.File]::ReadAllText((Join-Path $root 'src\base\Version.h'))
if ($versionText -notmatch '#define RM_RELEASE_VERSION "([0-9]+\.[0-9]+\.[0-9]+)"') { throw 'src\base\Version.h に RM_RELEASE_VERSION がありません' }
$version = $Matches[1]
$dir = Join-Path $root "build\release\RMEngine-$version"
if (-not (Test-Path -LiteralPath (Join-Path $dir 'RM_Engine.exe'))) { throw "$dir がありません (-SkipBuild を外す)" }

# 詰めるのは一覧にある物と README だけ (このフォルダーで試したときにできた物を混ぜない)
$list = [IO.File]::ReadAllText((Join-Path $dir 'RM_Engine.files.json')) | ConvertFrom-Json
$files = @('RM_Engine.files.json', 'README_ja.txt', 'README_en.txt') + @($list.files | ForEach-Object { $_.path })
foreach ($f in $files) { if (-not (Test-Path -LiteralPath (Join-Path $dir $f))) { throw "$f がありません" } }

$github = Join-Path $Out 'github'
$itch = Join-Path $Out 'itch.io'
foreach ($d in $github, $itch) {
    if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force }
    New-Item -ItemType Directory -Force $d | Out-Null
}
$archiveName = "RMEngine-$version.7z"
$archive = Join-Path $github $archiveName
& "$env:SystemRoot\System32\tar.exe" --format 7zip -cf $archive -C $dir @files
if ($LASTEXITCODE -ne 0) { Write-Host 'INSTALLER FAILED (7z)'; exit 1 }
$hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText((Join-Path $github 'latest.ini'), "[RMEngine]`r`nVersion=$version`r`nFile=$archiveName`r`nSha256=$hash`r`n", [Text.Encoding]::ASCII)

& $iscc /Q "/DBaseUrl=$BaseUrl" "/DOutDir=$itch" (Join-Path $PSScriptRoot 'installer.iss') | Out-Host
if ($LASTEXITCODE -ne 0) { Write-Host 'INSTALLER FAILED (Inno Setup)'; exit 1 }

Write-Host "INSTALLER OK: $Out"
Write-Host "  落とす場所: $BaseUrl"
Get-ChildItem -LiteralPath $Out -Recurse -File | ForEach-Object { Write-Host ("  {0} ({1:N0} bytes)" -f $_.FullName.Substring($Out.Length + 1), $_.Length) }
exit 0
