# Capture one still with the current build.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/shots/test -Res 960x540 -View beach
#   ... -Eye "-15,-58,3,-15,81.55,-8.19" -Tod 16.2 -T0 0.26
# Output: <Out>.bmp (port output), <Out>.png (if conversion succeeds), <Out>.log
# -View sets TW_DBGVIEW (reference DebugViews name; implemented in M0). -Eye overrides the camera.
param(
    [Parameter(Mandatory = $true)] [string] $Out,
    [string] $Res = '960x540',
    [string] $View = '',
    [string] $Tod = '',
    [string] $T0 = '0.26',
    [string] $Eye = '',
    [string] $Shot = '',
    [string] $ExtraEnv = '',
    [int] $TimeoutSec = 240,
    [switch] $NoPng,
    [switch] $NoT0
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
. (Join-Path $PSScriptRoot '_layout.ps1')
$lay = Get-TwLayout -Root $root
$outPath = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path $root $Out }
$dir = Split-Path -Parent $outPath
if ($dir) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }

$exeDir = Split-Path -Parent $lay.Exe
$osgBin = if ($lay.OsgDir) { Join-Path $lay.OsgDir 'bin' } else { '' }
$env:PATH = "$exeDir;$osgBin;" + $env:PATH
$plug = ''
if ($lay.OsgDir) {
    $pdir = Join-Path $lay.OsgDir 'bin'
    $cand = Get-ChildItem $pdir -Directory -Filter 'osgPlugins-*' -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
    if ($cand) { $plug = $cand.FullName }
}
if ($plug -and (Test-Path $plug)) { $env:OSG_LIBRARY_PATH = $plug } else { Remove-Item Env:OSG_LIBRARY_PATH -ErrorAction SilentlyContinue }
# osgVerse plugins built beside the exe (e.g. osgdb_verse_mesh) live in <exe_dir>/osgPlugins-*; append
# that directory so the app finds them without installing into the OSG SDK.
$plugExe = Get-ChildItem $exeDir -Directory -Filter 'osgPlugins-*' -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
if ($plugExe) { if ($env:OSG_LIBRARY_PATH) { $env:OSG_LIBRARY_PATH = $env:OSG_LIBRARY_PATH + ';' + $plugExe.FullName } else { $env:OSG_LIBRARY_PATH = $plugExe.FullName } }
# Local overlay/full worktree keeps the runtime assets under <app>/assets; an upstream
# worktree leaves TW_ASSET_DIR unset so the exe auto-downloads into <exe_dir>/../tidewater.
# --shot builds every target at TW_RES (the upstream reorg dropped this assignment; the 2560x1267
# reference captures and the 960 hash need it).
$env:TW_RES = $Res
if (-not $env:TW_ASSET_DIR -and (Test-Path (Join-Path $lay.App 'assets\audio'))) { $env:TW_ASSET_DIR = Join-Path $lay.App 'assets' }
if ($View) { $env:TW_DBGVIEW = $View }
if ($Eye) { $env:TW_EYE = $Eye }
if ($Shot) { $env:TW_SHOT = $Shot }
if ($Tod) { $env:TW_TOD = $Tod }
# ExtraEnv: "TW_BLOOM=0;TW_CC=1" (semicolon separated)
if ($ExtraEnv) {
    foreach ($kv in ($ExtraEnv -split ';')) {
        $i = $kv.IndexOf('=')
        if ($i -gt 0) { Set-Item -Path ("Env:" + $kv.Substring(0, $i).Trim()) -Value $kv.Substring($i + 1).Trim() }
    }
}

# Serialize demo runs with builds (same lock as tools/build.ps1): MSBuild cannot relink the exe
# while a demo has it loaded (LNK1104), and parallel demos distort FPS and GPU thermal state.
# The lock is released in the finally below (also on timeout / non-zero exit).
$lock = $lay.Lock
New-Item -ItemType Directory -Force -Path (Split-Path $lock) | Out-Null
$waited = 0
while ($true) {
    try {
        New-Item -ItemType Directory -Path $lock -ErrorAction Stop | Out-Null
        Set-Content -Path (Join-Path $lock 'owner') -Value "$PID shot $(Get-Date -Format o)" -ErrorAction SilentlyContinue
        break
    }
    catch {
        # Stale-lock recovery (same protocol as tools/build.ps1): a killed process can leave the
        # directory behind. Drop it when the recorded owner PID is dead, or when an owner-less
        # lock is older than 4 min and nothing is building/running.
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
        if ($waited -ge 600) { Write-Output 'TIMEOUT waiting for demo/build lock'; exit 125 }
        Start-Sleep -Seconds 2
        $waited += 2
    }
}
try {
$bmp = "$outPath.bmp"
$log = "$outPath.log"
Remove-Item $bmp, "$bmp_0.bmp", "$outPath.png", $log -ErrorAction SilentlyContinue
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $lay.Exe
$psi.Arguments = '--shot "' + $bmp + '"'
$psi.WorkingDirectory = $exeDir
$psi.UseShellExecute = $false
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.CreateNoWindow = $true
$p = [System.Diagnostics.Process]::Start($psi)
$stdout = $p.StandardOutput.ReadToEndAsync()
$stderr = $p.StandardError.ReadToEndAsync()
if (-not $p.WaitForExit($TimeoutSec * 1000)) {
    try { $p.Kill() } catch {}
    Write-Output "TIMEOUT after $TimeoutSec s: $Out"
    exit 124
}
$logText = $stdout.Result + "`n" + $stderr.Result
[IO.File]::WriteAllText($log, $logText)
if ($p.ExitCode -ne 0) { Write-Output "EXIT $($p.ExitCode) (see $log)"; exit $p.ExitCode }
$produced = "${bmp}_0.bmp"
# Wave 16 (ux7): TW_PANELSHOT_EXIT=1 makes the app write the panel PNGs and return 0 before the
# --shot BMP is produced. That is a completed panel-evidence run, not a failed/missing capture;
# the old code reported NO OUTPUT (exit 2) even though every panel PNG was on disk. Accept it
# only when the env var is set and the log shows the completed dump. Every other shot keeps the
# exact old BMP/PNG path and exit codes (NO OUTPUT=2, EXIT=n, TIMEOUT=124).
$panelExitOk = $false
if (-not (Test-Path $produced)) {
    $pe = $env:TW_PANELSHOT_EXIT
    $panelExitOk = ($pe -and $pe -ne '0' -and ($logText -match 'panel dumped:'))
    if (-not $panelExitOk) {
        if (Test-Path $bmp) { Copy-Item $bmp $produced -Force } else { Write-Output "NO OUTPUT (see $log)"; exit 2 }
    }
}
if (-not $panelExitOk) {
    if (Test-Path $bmp) { Move-Item $bmp "$outPath.raw.bmp" -Force -ErrorAction SilentlyContinue }
    if (-not $NoPng) {
        $conv = if (Test-Path (Join-Path $PSScriptRoot 'bmp2png.cjs')) { Join-Path $PSScriptRoot 'bmp2png.cjs' } else { Join-Path $root 'bmp2png.cjs' }
        & node $conv $produced "$outPath.png" 2>&1 | Out-Null
    }
}
} finally {
    Remove-Item $lock -Recurse -Force -ErrorAction SilentlyContinue
}
if ($panelExitOk) {
    Write-Output "OK $Out  ($Res)  panel evidence only (TW_PANELSHOT_EXIT; no bmp expected)  log=$log"
    $interesting = Select-String -Path $log -Pattern 'settings panel:|panel dumped:|final fps' -ErrorAction SilentlyContinue | Select-Object -Last 4
} else {
    Write-Output "OK $Out  ($Res)  log=$log"
    $interesting = Select-String -Path $log -Pattern 'missing|whale model|scanned props|groups,|individuals|audio: .*started|fish generated|final fps|steady fps|TW_DBGVIEW|fixed dt|shot:' -ErrorAction SilentlyContinue | Select-Object -Last 8
}
if ($interesting) { $interesting | ForEach-Object { Write-Output ("  " + $_.Line) } }
