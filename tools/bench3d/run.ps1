# 3D レンダラーの CPU ベンチマーク (tools/bench3d/Bench3D.cpp) を作って走らせる。GPU が要る。
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\bench3d\run.ps1 [-Frames 300] [-Case boxes|mesh|drag|lod|lodoff] [-Sky] [-Probe none|once|every]
param([int]$Frames = 300, [ValidateSet('boxes', 'mesh', 'drag', 'lod', 'lodoff')][string]$Case = 'boxes', [switch]$Sky,
      [ValidateSet('none', 'once', 'every')][string]$Probe = 'none')

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$out = Join-Path $root 'build\bench3d'
New-Item -ItemType Directory -Force $out | Out-Null

$sources = @(
    'tools\bench3d\Bench3D.cpp',
    'plugins\rm_engine\space3d\runtime\Renderer3D.cpp',
    'plugins\rm_engine\space3d\runtime\AmbientOcclusion.cpp',
    'plugins\rm_engine\space3d\runtime\Reflections.cpp',
    'plugins\rm_engine\space3d\runtime\PostEffects.cpp',
    'plugins\rm_engine\space3d\runtime\PostMath.cpp',
    'plugins\rm_engine\space3d\runtime\Motion.cpp',
    'plugins\rm_engine\space3d\runtime\Velocity.cpp',
    'plugins\rm_engine\space3d\runtime\DrawOrder.cpp',
    'plugins\rm_engine\space3d\runtime\Lighting.cpp',
    'plugins\rm_engine\space3d\runtime\View.cpp',
    'plugins\rm_engine\space3d\runtime\Transform.cpp',
    'plugins\rm_engine\space3d\runtime\Mesh.cpp',
    'plugins\rm_engine\space3d\runtime\MeshLod.cpp',
    'plugins\rm_engine\space3d\runtime\Toon.cpp',
    'plugins\rm_engine\space3d\runtime\Vrm.cpp',
    'plugins\rm_engine\space3d\editor\MeshSimplify.cpp',
    'plugins\rm_engine\space3d\runtime\Morph.cpp',
    'plugins\rm_engine\space3d\runtime\Impostor.cpp',
    'plugins\rm_engine\space3d\runtime\Skeleton.cpp',
    'plugins\rm_engine\space3d\runtime\Primitives.cpp',
    'plugins\rm_engine\space3d\runtime\RendererShaders.cpp',
    'plugins\rm_engine\space3d\runtime\SkyShader.cpp',
    'plugins\rm_engine\space3d\runtime\Fbx.cpp',
    'plugins\rm_engine\space3d\runtime\Inflate.cpp',
    'plugins\rm_engine\space3d\runtime\TexturePixels.cpp',
    'plugins\rm_engine\space3d\runtime\TextureFile.cpp',
    'src\platform\Image.cpp',
    'src\base\Json.cpp',
    'src\base\Base64.cpp',
    'src\base\Profiler.cpp',
    'src\platform\GpuProfiler.cpp',
    'src\base\Utf.cpp',
    'src\base\Log.cpp'
) | ForEach-Object { '"' + (Join-Path $root $_) + '"' }
# 自動の LOD の段を作る meshoptimizer (lod / lodoff の場合。エディターと同じ物)
$sources += Get-ChildItem (Join-Path $root 'src\third_party\meshoptimizer\src\*.cpp') | ForEach-Object { '"' + $_.FullName + '"' }

$cmd = "`"$vcvars`" >nul && cl /nologo /std:c++20 /O2 /EHsc /MT /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE " +
       "/I`"$root\src`" /I`"$root\plugins`" /I`"$root\src\third_party\meshoptimizer\src`" /Fo`"$out\\`" /Fe`"$out\Bench3D.exe`" $($sources -join ' ') " +
       "/link d3d11.lib dxgi.lib d3dcompiler.lib d2d1.lib windowscodecs.lib ole32.lib"
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { Write-Host 'BENCH BUILD FAILED'; exit $LASTEXITCODE }
$probeArg = switch ($Probe) { 'once' { 'probe' } 'every' { 'probeframe' } default { $null } }
& (Join-Path $out 'Bench3D.exe') $Frames $Case $(if ($Sky) { 'sky' }) $probeArg
exit $LASTEXITCODE
