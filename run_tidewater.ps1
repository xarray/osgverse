# Launch osgVerse_Game_TideWater from the source build (no install step needed).
# Usage:  .\run_tidewater.ps1 [-Res 1600x900] [-Fullscreen] [--shot D:\tmp\frame.bmp]
# Works in both layouts (auto-detected by tools/_layout.ps1):
#   overlay  -- this repo: osgverse/ engine snapshot + port, build/verse
#   upstream -- an osgVerse worktree / gitee PR branch: applications/game_tidewater, build/
#               (set TW_BUILD_DIR to pick another build directory; default `build`)
param(
    [Parameter(ValueFromRemainingArguments = $true)] [string[]] $ExtraArgs,
    [string] $Res = '1280x720',
    [switch] $Fullscreen
)
$root = $PSScriptRoot
. (Join-Path $root 'tools\_layout.ps1')
$lay = Get-TwLayout -Root $root

if (-not (Test-Path $lay.Exe)) {
    Write-Output "osgVerse_Game_TideWater.exe not found: $($lay.Exe)"
    Write-Output "Build it first:  powershell -NoProfile -ExecutionPolicy Bypass -File tools\build.ps1"
    exit 1
}

# OSG DLLs first, then the build output (the exe looks for ../shaders next to bin/).
$exeDir = Split-Path -Parent $lay.Exe
$osgBin = if ($lay.OsgDir) { Join-Path $lay.OsgDir 'bin' } else { '' }
$env:PATH = "$exeDir;$osgBin;" + $env:PATH
$plug = if ($lay.OsgDir) { Join-Path $lay.OsgDir 'bin\osgPlugins-3.7.0' } else { '' }
if ($plug -and (Test-Path $plug)) { $env:OSG_LIBRARY_PATH = $plug }
else {
    $plug2 = Join-Path $exeDir 'osgPlugins-3.7.0'
    if (Test-Path $plug2) { $env:OSG_LIBRARY_PATH = $plug2 }
}

# Runtime assets live in <exe_dir>/../tidewater and are downloaded/converted automatically on the
# first launch by download_assets.py (see applications/game_tidewater/assets/MANIFEST.md). Set
# TW_ASSET_DIR to point at another asset directory.
$env:TW_RES = $Res
if ($Fullscreen) { $env:TW_FULLSCREEN = '1' } else { Remove-Item Env:TW_FULLSCREEN -ErrorAction SilentlyContinue }

# Useful switches:
#   TW_MSAA=0          disable multisampling (diagnostics)
#   TW_SNAPMAIN=1      --shot captures the main camera HDR target instead of the composite pass
#   TW_DBG=1           flat magenta debug shaders
#   TW_ONLY=ocean|sky  render a single layer

Set-Location $exeDir
& ".\osgVerse_Game_TideWater.exe" @ExtraArgs
