# 配布用のフォルダーと zip を作る (itch.io。docs/PLUGIN_DISTRIBUTION.md 8-c)。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\make_release.ps1 [-Out <フォルダー>]
#
#   -Out   出す先 (既定: build\release)。中に RMEngine-<版>\ と RMEngine-<版>.zip
#
# 入れるのはエディターだけ: プラグインは 1 つも組み込まず (/p:RmEditorOnly=true)、外のライブラリも入らない。
# 版は src\base\Version.h の RM_RELEASE_VERSION。ビルドの出す先は build\editor_only\ で、制作中のビルドとは混ざらない。
# 入れるファイルは、ビルドが書く RM_Engine.files.json にある物とその一覧だけ (.pdb・.lib・rmgen.exe は入らない)。
# 作った PC のパスが残っていたら失敗にする。itch.io へは送らない (送るのは人がする)。
param([string]$Out = '')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $Out) { $Out = Join-Path $root 'build\release' }
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)

$versionText = [IO.File]::ReadAllText((Join-Path $root 'src\base\Version.h'))
if ($versionText -notmatch '#define RM_RELEASE_VERSION "([0-9]+\.[0-9]+\.[0-9]+)"') { throw 'src\base\Version.h に RM_RELEASE_VERSION がありません' }
$version = $Matches[1]
$name = "RMEngine-$version"

# --- ビルド ---
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) { throw 'MSBuild が見つかりません' }
New-Item -ItemType Directory -Force (Join-Path $root 'build') | Out-Null
$log = Join-Path $root 'build\msbuild_release.log'
& $msbuild (Join-Path $root 'src\RM_Engine.vcxproj') /nologo /v:minimal /m /p:Configuration=Release /p:Platform=x64 /p:RmEditorOnly=true "/flp:LogFile=$log;Verbosity=normal;Encoding=UTF-8" | Out-Host
if ($LASTEXITCODE -ne 0) { Write-Host "RELEASE FAILED (build). Log: $log"; exit 1 }

# --- 要る物だけを写す ---
$bin = Join-Path $root 'build\editor_only\bin\x64\Release'
$dir = Join-Path $Out $name
$zip = Join-Path $Out "$name.zip"
if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
$list = [IO.File]::ReadAllText((Join-Path $bin 'RM_Engine.files.json')) | ConvertFrom-Json
$files = @('RM_Engine.files.json') + @($list.files | ForEach-Object { $_.path })
$bad = @($files | Where-Object { $_ -like 'Plugins/*' })
if ($bad.Count -gt 0) { Write-Host "RELEASE FAILED (プラグインが混ざっています: $($bad[0]))"; exit 1 }
foreach ($f in $files) {
    $to = Join-Path $dir $f
    New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
    Copy-Item -LiteralPath (Join-Path $bin $f) -Destination $to
}

# --- 作った PC のパスが残っていないか (UTF-8 と UTF-16 の両方。区切りは \ と / と、JSON の \\) ---
$latin = [Text.Encoding]::GetEncoding(28591)
$needles = @($root, $env:USERPROFILE) | ForEach-Object { $_; $_.Replace('\', '/'); $_.Replace('\', '\\') } | Select-Object -Unique
$found = 0
foreach ($f in Get-ChildItem -LiteralPath $dir -Recurse -File) {
    $text = $latin.GetString([IO.File]::ReadAllBytes($f.FullName))
    foreach ($n in $needles) {
        foreach ($enc in [Text.Encoding]::UTF8, [Text.Encoding]::Unicode) {
            if ($text.IndexOf($latin.GetString($enc.GetBytes($n)), [StringComparison]::OrdinalIgnoreCase) -ge 0) {
                Write-Host "この PC のパスが残っています: $($f.Name)"
                $found++
            }
        }
    }
}
if ($found -gt 0) { Write-Host 'RELEASE FAILED (パス)'; exit 1 }

# --- zip (中の区切りは /。一番上は RMEngine-<版>/) ---
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($f in $files) {
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, (Join-Path $dir $f), "$name/$f", [IO.Compression.CompressionLevel]::Optimal)
    }
} finally { $archive.Dispose() }
Write-Host ("RELEASE OK: {0} ({1} files, {2:N1} MB)" -f $zip, $files.Count, ((Get-Item -LiteralPath $zip).Length / 1MB))
exit 0
