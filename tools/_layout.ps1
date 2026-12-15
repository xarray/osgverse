# Shared layout detection for the Tidewater build/shot/run scripts.
# Two supported trees:
#   overlay  : this repo layout -- osgverse/ (engine snapshot + port), tools/, docs/, build/verse
#   upstream : an osgVerse worktree -- applications/game_tidewater, assets/shaders/tidewater, build/
#              (e.g. the gitee PR branch tidewater-osg, or an overlay applied to a fresh osgVerse)
function Get-TwLayout {
    param([string] $Root)
    $overlay = Test-Path (Join-Path $Root 'osgverse\applications\game_tidewater')
    if ($overlay) {
        return @{
            Layout    = 'overlay'
            App       = Join-Path $Root 'osgverse\applications\game_tidewater'
            ShaderSrc = Join-Path $Root 'osgverse\assets\shaders\tidewater'
            BuildDir  = Join-Path $Root 'build\verse'
            Exe       = Join-Path $Root 'build\verse\bin\osgVerse_Game_TideWater.exe'
            Shaders   = Join-Path $Root 'build\verse\shaders\tidewater'
            OsgDir    = Join-Path $Root 'build\sdk'
            Lock      = Join-Path $Root 'tmp\build.lock'
        }
    }
    $bd = if ($env:TW_BUILD_DIR) { $env:TW_BUILD_DIR }
          elseif (Test-Path (Join-Path $Root 'verse-build\compat_x64\CMakeCache.txt')) { Join-Path $Root 'verse-build\compat_x64' }
          elseif (Test-Path (Join-Path $Root 'build')) { Join-Path $Root 'build' }
          else { Join-Path $Root 'verse-build\compat_x64' }
    $osg = if ($env:OSG_ROOT) { $env:OSG_ROOT }
           elseif (Test-Path (Join-Path $Root '..\osg-build\compat_x64\sdk')) { (Join-Path $Root '..\osg-build\compat_x64\sdk') }
           elseif (Test-Path (Join-Path $Root 'build\sdk')) { Join-Path $Root 'build\sdk' } else { '' }
    return @{
        Layout    = 'upstream'
        App       = Join-Path $Root 'applications\game_tidewater'
        ShaderSrc = Join-Path $Root 'assets\shaders\tidewater'
        BuildDir  = $bd
        Exe       = Join-Path $bd 'bin\osgVerse_Game_TideWater.exe'
        Shaders   = Join-Path $bd 'shaders\tidewater'
        OsgDir    = $osg
        Lock      = Join-Path $Root 'tmp\build.lock'
    }
}
