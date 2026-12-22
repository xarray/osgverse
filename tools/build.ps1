# Build osgVerse_Game_TideWater and sync runtime shaders.
# Works in two layouts (auto-detected by tools/_layout.ps1):
#   overlay  (this repo: osgverse/ engine snapshot + port, build/verse)
#   upstream (osgVerse worktree / gitee PR branch: applications/game_tidewater, build/)
# Serializes builds with a directory lock under tmp/ so parallel agents do not race MSBuild.
#
#   pwsh -ExecutionPolicy Bypass -File tools/build.ps1
#   pwsh -ExecutionPolicy Bypass -File tools/build.ps1 -Target osgVerse_Game_TideWater -SyncOnly
param(
    [string] $Target = 'osgVerse_Game_TideWater',
    [switch] $SyncOnly,
    [switch] $Quiet
)
$ErrorActionPreference = 'Continue'  # native cmake warnings on stderr must not abort; exit codes are checked below
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
. (Join-Path $PSScriptRoot '_layout.ps1')
$lay = Get-TwLayout -Root $root
New-Item -ItemType Directory -Force -Path (Split-Path $lay.Lock) | Out-Null
$lock = $lay.Lock
$waited = 0
while ($true) {
    try {
        New-Item -ItemType Directory -Path $lock -ErrorAction Stop | Out-Null
        Set-Content -Path (Join-Path $lock 'owner') -Value "$PID build $(Get-Date -Format o)" -ErrorAction SilentlyContinue
        break
    } catch {
        # Stale-lock recovery: the lock is a directory, so a killed process can leave it behind.
        # If the recorded owner PID is dead -- or an owner-less lock is older than 4 min with no
        # build/demo process running -- drop it and retry instead of blocking every agent.
        $ownerFile = Join-Path $lock 'owner'
        $stale = $false
        if (Test-Path $ownerFile) {
            $parts = (Get-Content $ownerFile -ErrorAction SilentlyContinue -TotalCount 1) -split ' '
            $opid = 0
            if ($parts.Count -ge 1 -and [int]::TryParse($parts[0], [ref]$opid)) {
                if (-not (Get-Process -Id $opid -ErrorAction SilentlyContinue)) { $stale = $true }
            }
        } elseif (Test-Path $lock) {
            $age = ((Get-Date) - (Get-Item $lock).LastWriteTime).TotalSeconds
            $busy = Get-Process msbuild,cl,link,osgVerse_Game_TideWater -ErrorAction SilentlyContinue
            if ($age -gt 240 -and -not $busy) { $stale = $true }
        }
        if ($stale) {
            Remove-Item $lock -Recurse -Force -ErrorAction SilentlyContinue
            continue
        }
        if ($waited -ge 900) { throw 'timed out waiting for build lock' }
        Start-Sleep -Seconds 5
        $waited += 5
    }
}
try {
    $syncShaders = {
        $src = $lay.ShaderSrc
        $dst = $lay.Shaders
        if (Test-Path $src) {
            New-Item -ItemType Directory -Force -Path $dst | Out-Null
            Copy-Item (Join-Path $src '*') $dst -Force
        }
    }
    & $syncShaders
    if (-not $SyncOnly) {
        if ($lay.Layout -eq 'upstream' -and -not (Test-Path (Join-Path $lay.BuildDir 'CMakeCache.txt'))) {
            if (-not $lay.OsgDir) { Write-Output "upstream layout: set OSG_ROOT (or provide build/sdk) before the first configure"; exit 2 }
            $cfg = @('-S', $root, '-B', $lay.BuildDir, '-G', 'Visual Studio 18 2026', '-A', 'x64',
                     "-DOSG_ROOT=$($lay.OsgDir)", "-DCMAKE_INSTALL_PREFIX=$(Join-Path $lay.BuildDir 'sdk')",
                     '-DVERSE_BUILD_WITH_QT=OFF', '-DVERSE_BUILD_WITH_CUDA=OFF')
            if (-not $Quiet) { Write-Output ("configuring: cmake " + ($cfg -join ' ')) }
            & cmake @cfg 2>&1 | Select-Object -Last 6 | ForEach-Object { if (-not $Quiet) { Write-Output $_ } }
            if ($LASTEXITCODE -ne 0) { Write-Output "CONFIGURE FAILED ($LASTEXITCODE)"; exit $LASTEXITCODE }
        }
        $out = & cmake --build $lay.BuildDir --config Release --target $Target 2>&1
        $code = $LASTEXITCODE
        $tail = $out | Select-Object -Last 8
        if (-not $Quiet) { $tail | ForEach-Object { Write-Output $_ } }
        if ($code -ne 0) { Write-Output "BUILD FAILED ($code)"; exit $code }
        $exe = $lay.Exe
        if (Test-Path $exe) {
            $fi = Get-Item $exe
            Write-Output ("BUILD OK  exe={0}  {1}  {2}" -f $fi.Length, $fi.LastWriteTime, $exe)
        } else {
            Write-Output 'BUILD OK (target exe not found?)'
        }
    } else {
        Write-Output 'SHADERS SYNCED'
    }
} finally {
    Remove-Item $lock -Recurse -Force -ErrorAction SilentlyContinue
}

