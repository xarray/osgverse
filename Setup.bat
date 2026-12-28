@echo off
setlocal enabledelayedexpansion
chcp 65001
rem The bundled GNU sed rejects POSIX locale names that MSYS/Git-Bash exports.
rem Clear them in this batch scope so the automatic OSG patch/unpatch works.
set "LC_ALL="
set "LANG="

:: BuildSystemMode: 0 = MSVC, 1 = WASM, 2 = Harmony
:: BuildMode: 0 = compat, 1 = core, 2 = gles, 3 = webgl1, 4 = webgl2, 5 = android, 6 = harmony,
::            7 = webgpu (WebAssembly with gles-on-webgpu)
set BuildSystemMode=0
set BuildMode=-1
set BuildExitCode=0
set BuildGles2=0

:: Android build type (mode 5): Debug or Release, used for the Gradle task and build result paths
set AndroidBuildType=Debug
:: Android build type (mode 5): -Pabi for Gradle (ABI_FILTER) and -DOHOS_ARCH for Harmony
:: OHOS_ABI can override the Harmony architecture, e.g. set OHOS_ABI=x86_64 before
:: running mode 6 to build libs for the DevEco Studio x86_64 emulator.
set AndroidAbi=arm64-v8a
if defined OHOS_ABI set AndroidAbi=%OHOS_ABI%
:: Separate build directories per OHOS ABI so an x86_64 emulator build does not
:: overwrite the arm64-v8a SDK (arm64 keeps the historical unsuffixed names).
set HarmonySuffix=
if not "!AndroidAbi!"=="arm64-v8a" set HarmonySuffix=!AndroidAbi!
:: Android build type (mode 5): SDL2 version used by Android
set Sdl2Version=release-2.24.0

set QuietMode=0
set SourceCodePatched=0
set PatchedOldPolicies=0
set PatchedOsgTypes=0
set PatchedOsgaSeekpos=0
set PatchedOsgViewerConfig=0
set CurrentDir=%cd%
set OpenSceneGraphRoot=%CurrentDir%\..\OpenSceneGraph
:: Allow testing against a different OSG checkout (e.g. a git worktree for an older
:: release) without moving the default ..\OpenSceneGraph source tree.
if defined OSGVERSE_OSG_SOURCE set "OpenSceneGraphRoot=%OSGVERSE_OSG_SOURCE%"

:: PowerShell is used to keep the original timestamps of patched files, so that
:: patching/unpatching never looks like a source change to CMake/Ninja. If it is
:: not available the timestamps are left untouched, which is the old behaviour.
set UsePowerShellForTime=0
where powershell >nul 2>&1
if !errorlevel!==0 set UsePowerShellForTime=1

set OptionalDir=%1
if "!OptionalDir!"=="DEFAULT" (set BuildMode=0& set QuietMode=1)
if "!OptionalDir!"=="CORE" (set BuildMode=1& set QuietMode=1)
if "!OptionalDir!"=="GLES2" (set BuildMode=2& set BuildGles2=1& set QuietMode=1)
if "!OptionalDir!"=="GLES3" (set BuildMode=2& set BuildGles2=0& set QuietMode=1)
if "!OptionalDir!"=="WEBGL1" (set BuildMode=3& set QuietMode=1)
if "!OptionalDir!"=="WEBGL2" (set BuildMode=4& set QuietMode=1)
if "!OptionalDir!"=="ANDROID" (set BuildMode=5& set QuietMode=1)
if "!OptionalDir!"=="HARMONY" (set BuildMode=6& set QuietMode=1)
if "!OptionalDir!"=="WEBGPU" (set BuildMode=7& set QuietMode=1)
if not "!BuildMode!"=="" set OptionalDir=%2

if not "!OptionalDir!"=="" (
    set "OptionalDir=!OptionalDir:\=/!"
    set "LastCharOfOptionalDir=!OptionalDir:~-1!"
    if "!LastCharOfOptionalDir!"=="/" (set "OptionalDir=!OptionalDir:~0,-1!")
)
set GLES_LibPath="!OptionalDir!/libGLESv2.lib"
set EGL_LibPath="!OptionalDir!/libEGL.lib"
set AngleWasmRoot=!OptionalDir!

where cmake --version >nul 2>&1
if not %errorlevel%==0 (
    echo CMake not found. Please make sure it can be found in PATH variable.
    goto :fail
)

if not exist %OpenSceneGraphRoot%\ (
    git clone https://gitee.com/mirrors/OpenSceneGraph.git --depth 1 --branch OpenSceneGraph-3.6.5 %OpenSceneGraphRoot%\
    if not exist %OpenSceneGraphRoot%\ (
        echo OSG source folder not found. Please download and unzip it in ..\OpenSceneGraph.
        goto :fail
    )
)

:: Initialize osgVerse's own submodules (e.g. helpers/bim_reader and its nested
:: third_party/flatbuffers, glm; CDT is vendored in-tree). Without these the BIM plugins fail with
:: 'flatbuffers/flatbuffers.h: No such file or directory'.
if exist "%CurrentDir%\.gitmodules" (
    if exist "%CurrentDir%\.git" (
        echo Initializing osgVerse submodules...
        git submodule update --init --recursive
    )
)

if "!QuietMode!"=="1" (goto postsel)
echo How do you like to compile OSG and osgVerse?
echo -----------------------------------
echo Please Select:
echo 0. Desktop / OpenGL Compatible Mode
echo 1. Desktop / OpenGL Core Mode
echo 2. Desktop / OpenGL ES
echo 3. WASM / WebGL 1.0
echo 4. WASM / WebGL 2.0 (optional with osgEarth)
echo 5. Android / OpenGLES 3
echo 6. Harmony / OpenGLES 3
echo 7. WASM / WebGPU (Experimental, gles-on-webgpu)
echo q. Quit
echo -----------------------------------
set /p BuildMode="Enter selection [0-7] > "

:postsel
if "!BuildMode!"=="0" (
    set BuildResultChecker=build\sdk\lib\osgViewer.lib
    set CMakeResultChecker=build\osg_def\CMakeCache.txt
    goto precheck
)
if "!BuildMode!"=="1" (
    set BuildResultChecker=build\sdk_core\lib\osgViewer.lib
    set CMakeResultChecker=build\osg_core\CMakeCache.txt
    goto precheck
)
if "!BuildMode!"=="2" (
    set BuildResultChecker=build\sdk_es\lib\osgViewer.lib
    set CMakeResultChecker=build\osg_es\CMakeCache.txt

    if not exist %GLES_LibPath% (
        echo "libGLESv2.lib not found. Please run as follows: ./Setup.sh <path_of_libGLES>"
        goto :fail
    )
    if not exist %EGL_LibPath% (
        echo "libEGL.lib not found. Please run as follows: ./Setup.sh <path_of_libEGL>"
        goto :fail
    )
    goto precheck
)
if "!BuildMode!"=="3" (
    set BuildResultChecker=build\sdk_wasm\lib\libosgViewer.a
    set CMakeResultChecker=build\osg_wasm\CMakeCache.txt
    set BuildSystemMode=1
    goto precheck
)
if "!BuildMode!"=="4" (
    set BuildResultChecker=build\sdk_wasm2\lib\libosgViewer.a
    set CMakeResultChecker=build\osg_wasm2\CMakeCache.txt
    set BuildSystemMode=1
    goto precheck
)
if "!BuildMode!"=="5" (
    goto precheck_android
)
if "!BuildMode!"=="6" (
    set BuildResultChecker=build\sdk_harmony!HarmonySuffix!\lib\libosgViewer.so
    set CMakeResultChecker=build\osg_harmony!HarmonySuffix!\CMakeCache.txt
    set BuildSystemMode=2
    goto precheck
)
if "!BuildMode!"=="7" (
    set BuildResultChecker=build\sdk_wasm_webgpu\lib\libosgViewer.a
    set CMakeResultChecker=build\osg_webgpu\CMakeCache.txt
    set BuildSystemMode=1
    if not exist "!AngleWasmRoot!/include/GLES3/gl3.h" (
        echo gles-on-webgpu SDK not found. Please run as follows:
        echo   Setup.bat WEBGPU ^<your_path^>/angle-wasm-sdk
        goto :fail
    )
    goto precheck
)
if "!BuildMode!"=="q" (
    goto exit
)
echo Invalid option selected.
goto :fail

:: Check if CMake is already configured, or OSG is already built
:precheck
rem Source emsdk before any large compound block: %EMSDK% inside those blocks
rem is expanded when the block is parsed, before a late 'call' could define it.
if "!BuildSystemMode!"=="1" (
    if not defined EMSDK (
        set "EmsdkEnv=!CurrentDir!\..\emsdk\emsdk_env.bat"
        if exist "!EmsdkEnv!" (
            echo Loading Emscripten environment: !EmsdkEnv!
            call "!EmsdkEnv!"
        )
    )
    if defined EMSDK_PYTHON (
        set "PATH=!EMSDK_PYTHON!\..\Scripts;!PATH!"
    )
)
set SkipOsgBuild=0
set UseWasmOption=1
if exist %CurrentDir%\%BuildResultChecker% (
    set SkipOsgBuild=1
    if "!QuietMode!"=="0" (
        set /p RebuildFlag="Would you like to use current OSG built (default: yes)? (y/n) > "
        if /i "!RebuildFlag!"=="n" set SkipOsgBuild=0
    )
)

set BasicCmakeOptions=""
set BuildTypeString=Release
ver > nul
if "!BuildSystemMode!"=="0" (
    where msbuild -version >nul 2>&1
    if not %errorlevel%==0 (
        echo %errorlevel% MsBuild not found. Please start from Developer Command Prompt of Visual Studio.
        goto :fail
    )

    rem Get Visual Studio version
    for /f "tokens=1 delims=." %%a in ('msbuild -nologo -version 2^>^&1') do (
        set "MSBUILD_MAJOR=%%a"
        echo Found Visual Studio version: %%a
        goto found_msbuild
    )

:found_msbuild
    if "%MSBUILD_MAJOR%"=="18" (
        set "CMAKE_GENERATOR=Visual Studio 18 2026"
    ) else if "%MSBUILD_MAJOR%"=="17" (
        set "CMAKE_GENERATOR=Visual Studio 17 2022"
    ) else if "%MSBUILD_MAJOR%"=="16" (
        set "CMAKE_GENERATOR=Visual Studio 16 2019"
    ) else if "%MSBUILD_MAJOR%"=="15" (
        set "CMAKE_GENERATOR=Visual Studio 15 2017"
    ) else if "%MSBUILD_MAJOR%"=="14" (
        set "CMAKE_GENERATOR=Visual Studio 14 2015"
    ) else (
        echo Unsupported Visual Studio version: %MSBUILD_MAJOR%
        goto :fail
    )

    rem Desktop build
    if "!QuietMode!"=="0" (
        set /p DebugLibFlag="Would you like to build Debug libraries (default: Release)? (y/n) > "
        if /i "!DebugLibFlag!"=="y" set BuildTypeString=Debug
    )
    
    set ThirdPartyBuildDir=%CurrentDir%\build\3rdparty
    set BasicCmakeOptions=-G"%CMAKE_GENERATOR%" -A x64 -DCMAKE_CONFIGURATION_TYPES=!BuildTypeString!
    echo Using CMake generator: %CMAKE_GENERATOR%
    rem A cache generated by another VS version makes cmake fail with
    rem "generator does not match"; without this cleanup the script would keep
    rem building the stale .vcxproj files with the old toolset headers missing.
    if "!BuildMode!"=="0" (
        call :CleanStaleCmakeCache "%CurrentDir%\build\osg_def"
        call :CleanStaleCmakeCache "%CurrentDir%\build\verse_def"
    )
    if "!BuildMode!"=="1" (
        call :CleanStaleCmakeCache "%CurrentDir%\build\osg_core"
        call :CleanStaleCmakeCache "%CurrentDir%\build\verse_core"
    )
    if "!BuildMode!"=="2" (
        call :CleanStaleCmakeCache "%CurrentDir%\build\osg_es"
        call :CleanStaleCmakeCache "%CurrentDir%\build\verse_es"
    )
    if "!BuildMode!"=="2" (
        rem OpenGL ES
        if not "!SkipOsgBuild!"=="1" (
            set /p Gles2Flag="Would you like to compile GLES2 version (default: GLES3)? (y/n) > "
            if /i "!Gles2Flag!"=="y" set BuildGles2=1
        )
    )
)
if "!BuildSystemMode!"=="1" (
    where ninja --version >nul 2>&1
    if not !errorlevel!==0 (
        echo Ninja not found. Please make sure it can be found in PATH variable.
        goto :fail
    )

    rem WASM (WebGL 1 and WebGL 2)
    if not defined EMSDK (
        echo EMSDK variable not found. Please download Emscripten and run 'emsdk_env.bat' before current work.
        goto :fail
    )
    if not exist "!EMSDK!\" (
        echo EMSDK folder not found. Please download Emscripten and run 'emsdk_env.bat' before current work.
        goto :fail
    )

    if "!QuietMode!"=="0" (
        if not "!BuildMode!"=="7" (
            set /p Wasm64Flag="Would you like to use WASM 64bit (experimental, default: no)? (y/n) > "
            if /i "!Wasm64Flag!"=="y" set UseWasmOption=2
        )
    )
    set EmsdkToolchain="!EMSDK!\upstream\emscripten\cmake\Modules\Platform\Emscripten.cmake"
    set ThirdPartyBuildDir=%CurrentDir%\build\3rdparty_wasm
    set BasicCmakeOptions=-GNinja -DCMAKE_BUILD_TYPE=Release
)
if "!BuildSystemMode!"=="2" (
    if not defined HARMONY_CMD (
        echo HARMONY_CMD variable not found. Please download HarmonyCmd-26.x.x.zip and extract it to specified folder.
        goto :fail
    )
    if not exist %HARMONY_CMD%\ (
        echo HarmonyCmd folder not found. Please extract HarmonyCmd to folder and set variable HARMONY_CMD.
        goto :fail
    )

    rem Default architecture is arm64-v8a (aarch64). Alternatives: armeabi-v7a (arm-linux-ohos), x86_64 (x86_64-linux-ohos)
    set HarmonyToolchain="%HARMONY_CMD%\sdk\default\openharmony\native\build\cmake\ohos.toolchain.cmake"
    set "PATH=%HARMONY_CMD%\sdk\default\openharmony\native\build-tools\cmake\bin;%PATH%"
    set ThirdPartyBuildDir=%CurrentDir%\build\3rdparty_harmony!HarmonySuffix!
    set BasicCmakeOptions=-GNinja -DCMAKE_BUILD_TYPE=Release -DOHOS_ARCH=%AndroidAbi%

    rem Map the OHOS ABI name to its sysroot library directory
    if "!AndroidAbi!"=="arm64-v8a" (
        set HarmonySysrootArch=aarch64-linux-ohos
    ) else if "!AndroidAbi!"=="armeabi-v7a" (
        set HarmonySysrootArch=arm-linux-ohos
    ) else if "!AndroidAbi!"=="x86_64" (
        set HarmonySysrootArch=x86_64-linux-ohos
    ) else (
        set HarmonySysrootArch=aarch64-linux-ohos
    )
    set HarmonyLibDir="%HARMONY_CMD%/sdk/default/openharmony/native/sysroot/usr/lib/!HarmonySysrootArch!"
    set "HarmonyLibDir=!HarmonyLibDir:\=/!"
    set GLES_LibPath="!HarmonyLibDir!/libGLESv3.so"
    set EGL_LibPath="!HarmonyLibDir!/libEGL.so"
)

:: Compile 3rdparties
echo *** Building 3rdparty libraries...
if not exist %ThirdPartyBuildDir%\ mkdir %ThirdPartyBuildDir%
set ExtraOptions=""
set ExtraOptions2=""
if "!BuildSystemMode!"=="0" (
    if not "!SkipOsgBuild!"=="1" (
        cd %ThirdPartyBuildDir%
        cmake %BasicCmakeOptions% "%CurrentDir%\helpers\toolchain_builder"
        cmake --build . -j8 --config !BuildTypeString!
        if not !errorlevel! == 0 (goto exit)
    )
)
if "!BuildSystemMode!"=="1" (
    if not "!SkipOsgBuild!"=="1" (
        cd %ThirdPartyBuildDir%
        cmake %BasicCmakeOptions% -DCMAKE_TOOLCHAIN_FILE="%EmsdkToolchain%" -DUSE_WASM_OPTIONS=!UseWasmOption! "%CurrentDir%\helpers\toolchain_builder"
        cmake --build . -j8
        if not !errorlevel! == 0 (goto exit)
    )
)
if "!BuildSystemMode!"=="2" (
    if not "!SkipOsgBuild!"=="1" (
        cd %ThirdPartyBuildDir%
        cmake %BasicCmakeOptions% -DCMAKE_TOOLCHAIN_FILE="%HarmonyToolchain%" "%CurrentDir%\helpers\toolchain_builder"
        cmake --build . -j8
        if not !errorlevel! == 0 (goto exit)
    )
)

set ThirdDepOptions=%BasicCmakeOptions% -DVERSE_BUILD_3RDPARTIES=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5
set ThirdDepIncludes=-DFREETYPE_INCLUDE_DIR_freetype2=%CurrentDir%\helpers\toolchain_builder\freetype\include ^
                     -DFREETYPE_INCLUDE_DIR_ft2build=%CurrentDir%\helpers\toolchain_builder\freetype\include ^
                     -DJPEG_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\jpeg ^
                     -DPNG_PNG_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\png ^
                     -DZLIB_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\zlib
if "!BuildSystemMode!"=="0" (
    set ThirdDepOptions=!ThirdDepOptions! !ThirdDepIncludes! ^
        -DFREETYPE_LIBRARY_RELEASE=%ThirdPartyBuildDir%\freetype\!BuildTypeString!\freetype.lib ^
        -DJPEG_LIBRARY_RELEASE=%ThirdPartyBuildDir%\jpeg\!BuildTypeString!\jpeg.lib ^
        -DPNG_LIBRARY_RELEASE=%ThirdPartyBuildDir%\png\!BuildTypeString!\png.lib ^
        -DZLIB_LIBRARY_RELEASE=%ThirdPartyBuildDir%\zlib\!BuildTypeString!\zlib.lib ^
        -DTIFF_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\tiff;%ThirdPartyBuildDir%\tiff ^
        -DTIFF_LIBRARY_RELEASE=%ThirdPartyBuildDir%\tiff\!BuildTypeString!\tiff.lib;%ThirdPartyBuildDir%\jpeg\!BuildTypeString!\jpeg.lib
)
if "!BuildSystemMode!"=="1" (
    set ThirdDepOptions=!ThirdDepOptions! !ThirdDepIncludes! ^
        -DFREETYPE_LIBRARY_RELEASE=%ThirdPartyBuildDir%\freetype\libfreetype.a ^
        -DJPEG_LIBRARY_RELEASE=%ThirdPartyBuildDir%\jpeg\libjpeg.a ^
        -DPNG_LIBRARY_RELEASE=%ThirdPartyBuildDir%\png\libpng.a ^
        -DZLIB_LIBRARY_RELEASE=%ThirdPartyBuildDir%\zlib\libzlib.a
    if exist "%CurrentDir%\..\Dependencies\wasm\lib\libtiff.a" (
        set ThirdDepOptions=!ThirdDepOptions! ^
            -DTIFF_INCLUDE_DIR=%CurrentDir%\..\Dependencies\wasm\include ^
            -DTIFF_LIBRARY_RELEASE=%CurrentDir%\..\Dependencies\wasm\lib\libtiff.a
    )
)
if "!BuildSystemMode!"=="2" (
    set ThirdDepOptions=!ThirdDepOptions! !ThirdDepIncludes! ^
        -DFREETYPE_LIBRARY_RELEASE=%ThirdPartyBuildDir%\freetype\libfreetype.a ^
        -DJPEG_LIBRARY_RELEASE=%ThirdPartyBuildDir%\jpeg\libjpeg.a ^
        -DPNG_LIBRARY_RELEASE=%ThirdPartyBuildDir%\png\libpng.a ^
        -DZLIB_LIBRARY_RELEASE=%ThirdPartyBuildDir%\zlib\libzlib.a ^
        -DTIFF_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\tiff;%ThirdPartyBuildDir%\tiff ^
        -DTIFF_LIBRARY_RELEASE=%ThirdPartyBuildDir%\tiff\libtiff.a;%ThirdPartyBuildDir%\jpeg\libjpeg.a
)

:: Fix some OpenSceneGraph compile errors
set SedEXE=%CurrentDir%\wasm\sed.exe
if not "!SkipOsgBuild!"=="1" (
    echo *** Automatically patching source code...
    set SourceCodePatched=1

    if exist "%OpenSceneGraphRoot%\src\osgUtil\tristripper\include\detail\graph_array.h" (
        %SedEXE% -i.bak "s/std::mem_fun_ref/std::mem_fn/g" "%OpenSceneGraphRoot%\src\osgUtil\tristripper\include\detail\graph_array.h"
    )
    %SedEXE% -i.bak "s/if defined(__ANDROID__)/if defined(__EMSCRIPTEN__) || defined(__ANDROID__)/g" "%OpenSceneGraphRoot%\src\osgDB\FileUtils.cpp"
    %SedEXE% -i.bak "s/TARGET_EXTERNAL_LIBRARIES ${FREETYPE_LIBRARIES}/TARGET_EXTERNAL_LIBRARIES ${PNG_LIBRARY} ${FREETYPE_LIBRARIES}/g" "%OpenSceneGraphRoot%\src\osgPlugins\freetype\CMakeLists.txt"
    rem OSG <= 3.5 uses TARGET_LIBRARIES_VARS for the freetype plugin; add PNG there too.
    %SedEXE% -i.bak "s/SET(TARGET_LIBRARIES_VARS FREETYPE_LIBRARY )/SET(TARGET_LIBRARIES_VARS FREETYPE_LIBRARY PNG_LIBRARY)/g" "%OpenSceneGraphRoot%\src\osgPlugins\freetype\CMakeLists.txt"
    %SedEXE% -i.bak "s/SET(TARGET_LIBRARIES_VARS TIFF_LIBRARY)/SET(TARGET_LIBRARIES_VARS TIFF_LIBRARY JPEG_LIBRARY)/g" "%OpenSceneGraphRoot%\src\osgPlugins\tiff\CMakeLists.txt"
    %SedEXE% -i.bak "s/_FPOSOFF/(long long)/g" "%OpenSceneGraphRoot%\src\osgPlugins\osga\OSGA_Archive.cpp"
    rem Backport the VS2017 15.8+ fpos_t conversion branch that 3.6.x has.
    set PatchedOsgaSeekpos=0
    findstr /c:"#if defined(_CPPLIB_VER)//newer Dinkumware" "%OpenSceneGraphRoot%\src\osgPlugins\osga\OSGA_Archive.cpp" >nul 2>&1
    if !errorlevel!==0 (
        set PatchedOsgaSeekpos=1
        %SedEXE% -i.bak "s@#if defined(_CPPLIB_VER)//newer Dinkumware(eg: one included with VC++ 2003,2005)@#if (defined(_CPPLIB_VER) \&\& defined(_MSC_VER) \&\& _MSC_VER > 1914)\n    fpos_t position = pos;\n#elif defined(_CPPLIB_VER)//newer Dinkumware(eg: one included with VC++ 2003,2005)@g" "%OpenSceneGraphRoot%\src\osgPlugins\osga\OSGA_Archive.cpp"
    )
    %SedEXE% -i.bak "s/ADD_PLUGIN_DIRECTORY(cfg)/#ADD_PLUGIN_DIRECTORY(#cfg)/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/ADD_PLUGIN_DIRECTORY(obj)/#ADD_PLUGIN_DIRECTORY(#obj)/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/ADD_PLUGIN_DIRECTORY(ffmpeg)/#ADD_PLUGIN_DIRECTORY(#ffmpeg)/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/TIFF_FOUND AND OSG_CPP_EXCEPTIONS_AVAILABLE/TIFF_FOUND/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/PNG_FOUND AND OSG_CPP_EXCEPTIONS_AVAILABLE/PNG_FOUND/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    rem OSG <= 3.5 checks WIN32 before OSG_WINDOWING_SYSTEM is set, so quote the
    rem variable and only exclude the explicit "None" windowing system (GLES builds).
    %SedEXE% -i.bak "s/IF(WIN32 AND NOT ANDROID)/IF(WIN32 AND NOT ANDROID AND NOT \"${OSG_WINDOWING_SYSTEM}\" STREQUAL \"None\")/g" "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt"
    rem OSG <= 3.5 forgets to install the include/osgViewer/config/* headers (fixed later).
    set PatchedOsgViewerConfig=0
    findstr /c:"CONFIG_HEADER_FILES" "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt" >nul 2>&1
    if not !errorlevel!==0 (
        set PatchedOsgViewerConfig=1
        %SedEXE% -i.bak "s/FILE(GLOB LIB_COMMON_FILES config\/\*.cpp)/FILE(GLOB CONFIG_HEADER_FILES ${HEADER_PATH}\/config\/*)\nFILE(GLOB LIB_COMMON_FILES config\/*.cpp)/" "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt"
        %SedEXE% -i.bak "s/FOREACH(HEADERFILE ${TARGET_H_NO_MODULE_INSTALL})/FOREACH(HEADERFILE ${TARGET_H_NO_MODULE_INSTALL} ${CONFIG_HEADER_FILES})/" "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt"
    )
    rem CMake 4.x removed OLD behavior for policies that old OSG releases force to OLD.
    findstr /c:"cmake_policy(SET CMP0008 OLD)" "%OpenSceneGraphRoot%\CMakeLists.txt" >nul 2>&1
    if !errorlevel!==0 (
        set PatchedOldPolicies=1
        %SedEXE% -i.bak "s/cmake_policy(SET CMP0008 OLD)/cmake_policy(SET CMP0008 NEW)/g" "%OpenSceneGraphRoot%\CMakeLists.txt"
        %SedEXE% -i.bak "s/cmake_policy(SET CMP0020 OLD)/cmake_policy(SET CMP0020 NEW)/g" "%OpenSceneGraphRoot%\CMakeLists.txt"
    )
    %SedEXE% -i.bak "s/ANDROID_3RD_PARTY()/#ANDROID_3RD_PARTY(#)/g" "%OpenSceneGraphRoot%\CMakeLists.txt"
    rem Old OSG snapshots typedef int8_t on MSVC regardless of the toolset version,
    rem which clashes with <stdint.h> in modern MSVC. Guard it like 3.4.x/3.6.x do.
    set PatchedOsgTypes=0
    if exist "%OpenSceneGraphRoot%\include\osg\Types" (
        findstr /c:"#ifdef _MSC_VER" "%OpenSceneGraphRoot%\include\osg\Types" >nul 2>&1
        if !errorlevel!==0 (
            set PatchedOsgTypes=1
            %SedEXE% -i.bak "s/#ifdef _MSC_VER/#if defined(_MSC_VER) \&\& _MSC_VER < 1600/g" "%OpenSceneGraphRoot%\include\osg\Types"
        )
    )
    rem The OSG 3.2 ktx plugin header repeats the same unconditional MSVC typedefs.
    if exist "%OpenSceneGraphRoot%\src\osgPlugins\ktx\ReaderWriterKTX.h" (
        findstr /c:"#ifdef _MSC_VER" "%OpenSceneGraphRoot%\src\osgPlugins\ktx\ReaderWriterKTX.h" >nul 2>&1
        if !errorlevel!==0 (
            %SedEXE% -i.bak "s/#ifdef _MSC_VER/#if defined(_MSC_VER) \&\& _MSC_VER < 1600/g" "%OpenSceneGraphRoot%\src\osgPlugins\ktx\ReaderWriterKTX.h"
        )
    )
    rem OSG 3.2 x plugin compares an istream to 0, which modern MSVC rejects.
    if exist "%OpenSceneGraphRoot%\src\osgPlugins\x\directx.cpp" (
        %SedEXE% -i.bak "s/if (fin.getline(buf, sizeof(buf)) == 0)/if (fin.getline(buf, sizeof(buf)).fail())/g" "%OpenSceneGraphRoot%\src\osgPlugins\x\directx.cpp"
    )
    rem Fix WebGL running errors
    if "!BuildMode!"=="3" (
        %SedEXE% -i.bak "s#dlopen(#NULL;\/\/dlopen\/\/(#g" "%OpenSceneGraphRoot%\src\osgDB\DynamicLibrary.cpp"
        %SedEXE% -i.bak "s#isTexture2DArraySupported = validContext#isTexture2DArraySupported = isTexture3DSupported;\/\/validContext#g" "%OpenSceneGraphRoot%\src\osg\GLExtensions.cpp"
    )
    if "!BuildMode!"=="4" (
        %SedEXE% -i.bak "s#dlopen(#NULL;\/\/dlopen\/\/(#g" "%OpenSceneGraphRoot%\src\osgDB\DynamicLibrary.cpp"
        %SedEXE% -i.bak "s#isTexture2DArraySupported = validContext#isTexture2DArraySupported = isTexture3DSupported;\/\/validContext#g" "%OpenSceneGraphRoot%\src\osg\GLExtensions.cpp"
    )
    if "!BuildMode!"=="7" (
        %SedEXE% -i.bak "s#dlopen(#NULL;\/\/dlopen\/\/(#g" "%OpenSceneGraphRoot%\src\osgDB\DynamicLibrary.cpp"
        %SedEXE% -i.bak "s#isTexture2DArraySupported = validContext#isTexture2DArraySupported = isTexture3DSupported;\/\/validContext#g" "%OpenSceneGraphRoot%\src\osg\GLExtensions.cpp"
    )
    %SedEXE% -i.bak "s#ifndef GL_EXT_texture_compression_s3tc#if defined(GL_EXT_texture_compression_s3tc)==0 || defined(GL_EXT_texture_compression_s3tc_srgb)==0#g" "%OpenSceneGraphRoot%\include/osg/Texture"
    %SedEXE% -i.bak "s#glTexParameterf(target, GL_TEXTURE_LOD_BIAS, _lodbias)#;\/\/glTexParameterf(target, \/\/GL_TEXTURE_LOD_BIAS, _lodbias)#g" "%OpenSceneGraphRoot%\src\osg\Texture.cpp"
    %SedEXE% -i.bak "s#std::max#osg::maximum#g" "%OpenSceneGraphRoot%\src\osg\Texture.cpp"
    %SedEXE% -i.bak "s#case(GL_HALF_FLOAT):#case GL_HALF_FLOAT: case 0x8D61:#g" "%OpenSceneGraphRoot%\src\osg\Image.cpp"

    rem Fix OpenHarmony compilation errors
    if "!BuildMode!"=="6" (
        %SedEXE% -i.bak "s/ADD_DEFINITIONS(-DHAVE_PTHREAD_TESTCANCEL)/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_TESTCANCEL)/g" "%OpenSceneGraphRoot%\src\OpenThreads\pthreads\CMakeLists.txt"
        %SedEXE% -i.bak "s/ADD_DEFINITIONS(-DHAVE_PTHREAD_CANCEL)/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_CANCEL)/g" "%OpenSceneGraphRoot%\src\OpenThreads\pthreads\CMakeLists.txt"
        %SedEXE% -i.bak "s/ADD_DEFINITIONS(-DHAVE_PTHREAD_SETCANCELSTATE)/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_SETCANCELSTATE)/g" "%OpenSceneGraphRoot%\src\OpenThreads\pthreads\CMakeLists.txt"
        rem bim_reader is a third-party submodule; patch in place and revert at the end.
        rem OHOS libc++ has no floating-point std::from_chars, so parseDouble uses strtod.
        rem '0,/re/' limits the change to the first match (parseDouble), leaving formatDouble alone.
        %SedEXE% -i.bak "0,/#if defined(__APPLE__)/s//#if defined(__APPLE__) || defined(__OHOS__)/" "%CurrentDir%\helpers\bim_reader\src\core\DoubleConvert.h"
    )
    call :KeepOsgFileTimes
)

:: Compile OpenSceneGraph
echo *** Building OpenSceneGraph...
if "!BuildMode!"=="0" (
    rem OpenGL Compatible Profile
    if not exist %CurrentDir%\build\osg_def\ mkdir %CurrentDir%\build\osg_def
    set ExtraOptions=-DCMAKE_INSTALL_PREFIX=%CurrentDir%\build\sdk
    if not "!SkipOsgBuild!"=="1" (
        cd %CurrentDir%\build\osg_def
        cmake !ThirdDepOptions! !ExtraOptions! %OpenSceneGraphRoot%
        cmake --build . -j8 --target install --config !BuildTypeString!
        if not !errorlevel! == 0 (goto exit)
    )
)
if "!BuildMode!"=="1" (
    rem OpenGL Core Profile
    if not exist %CurrentDir%\build\osg_core\ mkdir %CurrentDir%\build\osg_core
    set ExtraOptions=-DOPENGL_PROFILE=GLCORE ^
        -DGLCORE_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\opengl ^
        -DOPENGL_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\opengl ^
        -DCMAKE_INSTALL_PREFIX=%CurrentDir%\build\sdk_core
    if not "!SkipOsgBuild!"=="1" (
        cd %CurrentDir%\build\osg_core
        echo "cmake !ThirdDepOptions! !ExtraOptions! %OpenSceneGraphRoot%"
        cmake !ThirdDepOptions! !ExtraOptions! %OpenSceneGraphRoot%
        cmake --build . -j8 --target install --config !BuildTypeString!
        if not !errorlevel! == 0 (goto exit)
    )
)
if "!BuildMode!"=="2" (
    rem OpenGL ES
    if not exist %CurrentDir%\build\osg_es\ mkdir %CurrentDir%\build\osg_es
    set ExtraOptions=-DOSG_WINDOWING_SYSTEM=None ^
        -DOPENGL_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\opengl ^
        -DEGL_LIBRARY=%EGL_LibPath% -DOPENGL_gl_LIBRARY=%GLES_LibPath% ^
        -DCMAKE_INSTALL_PREFIX=%CurrentDir%\build\sdk_es
    if not "!SkipOsgBuild!"=="1" (
        cd %CurrentDir%\build\osg_es
        if "!BuildGles2!"=="1" (
            cmake !ThirdDepOptions! !ExtraOptions! -DOPENGL_PROFILE=GLES2 %OpenSceneGraphRoot%
        ) else (
            cmake !ThirdDepOptions! !ExtraOptions! -DOPENGL_PROFILE=GLES3 %OpenSceneGraphRoot%
        )
        cmake --build . -j8 --target install --config !BuildTypeString!
        if not !errorlevel! == 0 (goto exit)
    )
)
if "!BuildMode!"=="3" (
    rem WASM toolchain: WebGL 1
    if not exist %CurrentDir%\build\osg_wasm\ mkdir %CurrentDir%\build\osg_wasm
    set ExtraOptions=-DCMAKE_TOOLCHAIN_FILE="%EmsdkToolchain%" ^
        -DCMAKE_INCLUDE_PATH=%CurrentDir%\helpers\toolchain_builder\opengl ^
        -DCMAKE_INSTALL_PREFIX=%CurrentDir%\build\sdk_wasm ^
        -DUSE_WASM_OPTIONS=!UseWasmOption! ^
        -DOSG_SOURCE_DIR=%OpenSceneGraphRoot% ^
        -DOSG_BUILD_DIR=%CurrentDir%\build\osg_wasm\osg
    if not "!SkipOsgBuild!"=="1" (
        cd %CurrentDir%\build\osg_wasm
        cmake !ThirdDepOptions! !ExtraOptions! %CurrentDir%\helpers\osg_builder\wasm
        cmake --build . -j8 --target install --config Release
        if not !errorlevel! == 0 (goto exit)
    )
)
if "!BuildMode!"=="4" (
    rem WASM toolchain: WebGL 2
    if not exist %CurrentDir%\build\osg_wasm2\ mkdir %CurrentDir%\build\osg_wasm2
    set ExtraOptions=-DCMAKE_TOOLCHAIN_FILE="%EmsdkToolchain%" ^
        -DCMAKE_INCLUDE_PATH=%CurrentDir%\helpers\toolchain_builder\opengl ^
        -DCMAKE_INSTALL_PREFIX=%CurrentDir%\build\sdk_wasm2 ^
        -DUSE_WASM_OPTIONS=!UseWasmOption! ^
        -DOSG_SOURCE_DIR=%OpenSceneGraphRoot% ^
        -DOSG_BUILD_DIR=%CurrentDir%\build\osg_wasm2\osg
    if not "!SkipOsgBuild!"=="1" (
        cd %CurrentDir%\build\osg_wasm2
        cmake !ThirdDepOptions! !ExtraOptions! %CurrentDir%\helpers\osg_builder\wasm2
        cmake --build . -j8 --target install --config Release
        if not !errorlevel! == 0 (goto exit)
    )
)
if "!BuildMode!"=="7" (
    rem WASM toolchain: WebGPU, with GLES 3 served by gles-on-webgpu.
    rem No GL emulation flags here: every gl*() call must resolve to gles-on-webgpu
    if not exist %CurrentDir%\build\osg_webgpu\ mkdir %CurrentDir%\build\osg_webgpu
    set ExtraOptions=-DCMAKE_TOOLCHAIN_FILE="%EmsdkToolchain%" ^
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 ^
        -DCMAKE_INSTALL_PREFIX=%CurrentDir%\build\sdk_wasm_webgpu ^
        -DOSG_SOURCE_DIR=%OpenSceneGraphRoot% ^
        -DOSG_BUILD_DIR=%CurrentDir%\build\osg_webgpu\osg ^
        -DANGLE_INCLUDE_DIR=!AngleWasmRoot!/include ^
        -DOPENGL_INCLUDE_DIR=!AngleWasmRoot!/include ^
        -DEGL_INCLUDE_DIR=!AngleWasmRoot!/include ^
        -DOPENGL_gl_LIBRARY=!AngleWasmRoot!/lib/libGLESv2_EGL.a ^
        -DEGL_LIBRARY=!AngleWasmRoot!/lib/libGLESv2_EGL.a
    if not "!SkipOsgBuild!"=="1" (
        cd %CurrentDir%\build\osg_webgpu
        cmake !ThirdDepOptions! !ExtraOptions! %CurrentDir%\helpers\osg_builder\webgpu
        cmake --build . -j8 --target install
        if not !errorlevel! == 0 (goto exit)
    )
    if not exist %CurrentDir%\build\sdk_wasm_webgpu\lib\libosgViewer.a (
        echo libosgViewer.a was not installed in build\sdk_wasm_webgpu\lib
        goto :fail
    )
)
if "!BuildMode!"=="6" (
    rem Harmony: OpenGLES 3
    if not exist %CurrentDir%\build\osg_harmony!HarmonySuffix!\ mkdir %CurrentDir%\build\osg_harmony!HarmonySuffix!
    set ExtraOptions=-DCMAKE_TOOLCHAIN_FILE="%HarmonyToolchain%" -DOSG_WINDOWING_SYSTEM=None ^
        -DOPENGL_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\opengl;%CurrentDir%\helpers\osg_builder\ohos ^
        -DEGL_LIBRARY=%EGL_LibPath% -DOPENGL_gl_LIBRARY=%GLES_LibPath% ^
        -DCMAKE_INSTALL_PREFIX=%CurrentDir%\build\sdk_harmony!HarmonySuffix! ^
        -D_OPENTHREADS_ATOMIC_USE_GCC_BUILTINS_EXITCODE="0"
    if not "!SkipOsgBuild!"=="1" (
        cd %CurrentDir%\build\osg_harmony!HarmonySuffix!
        cmake !ThirdDepOptions! !ExtraOptions! -DOPENGL_PROFILE=GLES3 %OpenSceneGraphRoot%
        cmake --build . -j8 --target install
        if not !errorlevel! == 0 (goto exit)
    )
)

:: Build osgEarth (Optional)
set WithOsgEarth=0
if "!BuildMode!"=="4" (
    if exist %CurrentDir%\..\osgearth-wasm\ (
        echo *** Building osgEarth 2.10...
        if not exist %CurrentDir%\build\osgearth_wasm2\ mkdir %CurrentDir%\build\osgearth_wasm2
        set ExtraOptions2=-DOSG_DIR=%CurrentDir%\build\sdk_wasm2 ^
            -DTHIRDPARTY_ROOT=%CurrentDir%\..\Dependencies\wasm ^
            -DUSE_WASM_OPTIONS=!UseWasmOption! ^
            -DOSGEARTH_SOURCE_DIR=%CurrentDir%\..\osgearth-wasm ^
            -DOSGEARTH_BUILD_DIR=%CurrentDir%\build\osgearth_wasm2\osgearth
        cd %CurrentDir%\build\osgearth_wasm2
        cmake %BasicCmakeOptions% !ExtraOptions! !ExtraOptions2! %CurrentDir%\helpers\osg_builder\wasm2_oe
        cmake --build . -j8 --target install --config Release
        set WithOsgEarth=1
    ) else (
        echo osgEarth-WASM not found. Please download it and unzip in ..\osgearth-wasm if you wish.
    )
)

:: Build osgVerse
echo *** Building osgVerse...
set OsgRootLocation=""
if "!BuildMode!"=="0" (
    rem Desktop: OpenGL Compatible Profile
    if not exist %CurrentDir%\build\verse_def\ mkdir %CurrentDir%\build\verse_def
    cd %CurrentDir%\build\verse_def
    cmake !ThirdDepOptions! !ExtraOptions! -DOSG_ROOT="%CurrentDir%\build\sdk" %CurrentDir%
    if not !errorlevel! == 0 (goto exit)
    cmake --build . -j8 --target install --config !BuildTypeString!
    if not !errorlevel! == 0 (goto exit)
)
if "!BuildMode!"=="1" (
    rem Desktop: OpenGL Core Profile
    if not exist %CurrentDir%\build\verse_core\ mkdir %CurrentDir%\build\verse_core
    cd %CurrentDir%\build\verse_core
    set ExtraOptions2=-DOPENGL_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\opengl
    cmake !ThirdDepOptions! !ExtraOptions! !ExtraOptions2! -DOSG_ROOT="%CurrentDir%\build\sdk_core" %CurrentDir%
    if not !errorlevel! == 0 (goto exit)
    cmake --build . -j8 --target install --config !BuildTypeString!
    if not !errorlevel! == 0 (goto exit)
)
if "!BuildMode!"=="2" (
    rem Desktop: OpenGL ES
    if not exist %CurrentDir%\build\verse_es\ mkdir %CurrentDir%\build\verse_es
    cd %CurrentDir%\build\verse_es
    set ExtraOptions2=-DOPENGL_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\opengl ^
                      -DOSG_EGL_LIBRARY=%EGL_LibPath% -DOSG_GLES_LIBRARY=%GLES_LibPath%
    cmake !ThirdDepOptions! !ExtraOptions! !ExtraOptions2! -DOSG_ROOT="%CurrentDir%\build\sdk_es" %CurrentDir%
    if not !errorlevel! == 0 (goto exit)
    cmake --build . -j8 --target install --config !BuildTypeString!
    if not !errorlevel! == 0 (goto exit)
)
if "!BuildMode!"=="3" (
    rem WASM toolchain: WebGL 1
    if not exist %CurrentDir%\build\verse_wasm\ mkdir %CurrentDir%\build\verse_wasm
    set OsgRootLocation=%CurrentDir%\build\sdk_wasm
    cd %CurrentDir%\build\verse_wasm
    cmake !ThirdDepOptions! !ExtraOptions! -DUSE_WASM_OPTIONS=!UseWasmOption! -DOSG_ROOT="!OsgRootLocation!" %CurrentDir%
    cmake --build . -j8 --target install --config Release
    if not !errorlevel! == 0 (goto exit)
)
if "!BuildMode!"=="4" (
    rem WASM toolchain: WebGL 2
    if not exist %CurrentDir%\build\verse_wasm2\ mkdir %CurrentDir%\build\verse_wasm2
    set OsgRootLocation=%CurrentDir%\build\sdk_wasm2
    cd %CurrentDir%\build\verse_wasm2
    cmake !ThirdDepOptions! !ExtraOptions! -DUSE_WASM_OPTIONS=!UseWasmOption! -DUSE_WASM_OSGEARTH=!WithOsgEarth! -DOSG_ROOT="!OsgRootLocation!" %CurrentDir%
    cmake --build . -j8 --target install --config Release
    if not !errorlevel! == 0 (goto exit)
)
if "!BuildMode!"=="6" (
    rem Harmony toolchain: OpenGL ES
    if not exist %CurrentDir%\build\verse_harmony!HarmonySuffix!\ mkdir %CurrentDir%\build\verse_harmony!HarmonySuffix!
    cd %CurrentDir%\build\verse_harmony!HarmonySuffix!
    set ExtraOptions2=-DOPENGL_INCLUDE_DIR=%CurrentDir%\helpers\toolchain_builder\opengl ^
                      -DOSG_EGL_LIBRARY=%EGL_LibPath% -DOSG_GLES_LIBRARY=%GLES_LibPath% -DVERSE_ENABLE_GLFW=OFF
    cmake !ThirdDepOptions! !ExtraOptions! !ExtraOptions2! -DOSG_ROOT="%CurrentDir%\build\sdk_harmony!HarmonySuffix!" %CurrentDir%
    cmake --build . -j8 --target install
    if not !errorlevel! == 0 (goto exit)
)
if "!BuildMode!"=="7" (
    rem WASM toolchain: WebGPU, with GLES 3 served by gles-on-webgpu.
    rem Only the libraries are built: the wasm demos shipped with osgVerse target
    rem WebGL 2 (SDL window + -sFULL_ES3), which this build does not use.
    if not exist %CurrentDir%\build\verse_wasm_webgpu\ mkdir %CurrentDir%\build\verse_wasm_webgpu
    cd %CurrentDir%\build\verse_wasm_webgpu
    cmake !ThirdDepOptions! !ExtraOptions! -DUSE_WASM_OPTIONS=!UseWasmOption! -DVERSE_USE_WEBGPU=ON ^
        -DVERSE_BUILD_EXAMPLES=OFF -DVERSE_ENABLE_GLFW=OFF -DVERSE_BUILD_WITH_CUDA=OFF ^
        -DOSG_GLES_INCLUDE_DIR=!AngleWasmRoot!/include ^
        -DOSG_GLES_LIBRARY=!AngleWasmRoot!/lib/libGLESv2_EGL.a ^
        -DOSG_EGL_LIBRARY=!AngleWasmRoot!/lib/libGLESv2_EGL.a ^
        -DCMAKE_C_FLAGS="-I!AngleWasmRoot!/include" ^
        -DCMAKE_CXX_FLAGS="-I!AngleWasmRoot!/include" ^
        -DOSG_ROOT="%CurrentDir%\build\sdk_wasm_webgpu" %CurrentDir%
    cmake --build . -j8 --config Release --target osgVerseDependency osgVerseAnimation osgVerseModeling ^
        osgVerseReaderWriter osgVersePipeline osgVerseScript osgVerseWrappers osgVerseUI osgVerseAI ^
        osgdb_verse_ktx osgdb_verse_image osgdb_verse_tiles osgdb_verse_ogc osgdb_verse_web osgdb_verse_3dgs
    if not !errorlevel! == 0 (goto exit)

    rem The WebGPU demos are configured as their own projects because a WebGPU
    rem build links different libraries than the WebGL 2 build above.
    for %%D in (wgpu_simple_demo:wgpu_simple_wasm wgpu_earth_demo:wgpu_earth_wasm wgpu_gaussian_demo:wgpu_gaussian_wasm) do (
        for /f "tokens=1,2 delims=:" %%A in ("%%D") do (
            echo *** Building wasm\%%A...
            if not exist %CurrentDir%\build\%%B\ mkdir %CurrentDir%\build\%%B
            cd %CurrentDir%\build\%%B
            cmake !BasicCmakeOptions! -DCMAKE_TOOLCHAIN_FILE="%EmsdkToolchain%" ^
                -DANGLE_WASM_ROOT=!AngleWasmRoot! ^
                -DOSG_SDK=%CurrentDir%\build\sdk_wasm_webgpu ^
                -DVERSE_BUILD=%CurrentDir%\build\verse_wasm_webgpu ^
                -DOSGVERSE_SRC=%CurrentDir% ^
                -DTHIRDPARTY_WASM=%ThirdPartyBuildDir% ^
                %CurrentDir%\wasm\%%A
            cmake --build . -j8
            if not !errorlevel! == 0 (goto exit)
        )
    )
    echo The pages are ready:
    echo   build\wgpu_simple_wasm\out\osgVerse_WebGPUSimple.html
    echo   build\wgpu_earth_wasm\out\osgVerse_WebGPUEarth.html
    echo   build\wgpu_gaussian_wasm\out\osgVerse_WebGPUGaussian.html
    echo Serve one output folder with wasm\run_webserver.py ^(COOP/COEP headers are required for SharedArrayBuffer^)
)
goto exit

:: Android / gradle
:precheck_android
set SedEXE=%CurrentDir%\wasm\sed.exe
set Sdl2Root=%CurrentDir%\..\SDL2
set GradleLocalPropFile=%CurrentDir%\android\local.properties
set GradleSettingsFile=%CurrentDir%\android\settings.gradle

:: OpenSceneGraph 3.6.x only checks OSG_GLES1/GLES2 in the Android branch of
:: getGLExtensionFuncPtr(), so an OPENGL_PROFILE=GLES3 build (passed by
:: android/osg/build.gradle) leaves 'handle' undeclared. GLES3 symbols are exported by
:: libGLESv2.so as well, so reuse the GLES2 branch. This patch must live here because the
:: Android flow jumps over the generic patch block above, and it is kept afterwards since
:: Gradle builds OSG from source and may recompile it at any time.
findstr /c:"defined(OSG_GLES3_AVAILABLE) || defined(OSG_GLES2_AVAILABLE)" "%OpenSceneGraphRoot%\src\osg\GLExtensions.cpp" >nul 2>&1
if not !errorlevel!==0 (
    %SedEXE% -i.bak "s/#elif defined(OSG_GLES2_AVAILABLE)/#elif defined(OSG_GLES3_AVAILABLE) || defined(OSG_GLES2_AVAILABLE)/g" "%OpenSceneGraphRoot%\src\osg\GLExtensions.cpp"
    call :KeepOsgFileTimes
)

where gradle -v >nul 2>&1
if not %errorlevel%==0 (
    echo Gradle failed. Please make sure it can be found in PATH variable and JAVA_HOME points to JDK 11 or 17.
    goto :fail
)

if not exist %Sdl2Root%\ (
    echo SDL2 source folder not found. Cloning %Sdl2Version% in ..\SDL2...
    git clone --depth 1 --branch %Sdl2Version% https://github.com/libsdl-org/SDL.git %Sdl2Root%\
    if not exist %Sdl2Root%\ (
        echo SDL2 source folder not found. Please download and unzip it in ..\SDL2.
        goto :fail
    )
)

:: Migrate the deprecated ndk.dir entry to ndk.path (read by gradle.ext.ndkPath)
if exist "%GradleLocalPropFile%" (
    findstr /b /c:"ndk.dir=" "%GradleLocalPropFile%" >nul 2>&1
    if !errorlevel!==0 (
        %SedEXE% -i.bak "s/^ndk\.dir=/ndk.path=/" "%GradleLocalPropFile%"
        echo Replaced deprecated ndk.dir with ndk.path in local.properties...
    )
)

if not exist %GradleLocalPropFile% (
    if defined ANDROID_SDK (
        if defined ANDROID_NDK (
            set "AndroidPathSDK0=!ANDROID_SDK!"
            set "AndroidPathNDK0=!ANDROID_NDK!"
            set "AndroidPathSDK=!AndroidPathSDK0:\=/!"
            set "AndroidPathNDK=!AndroidPathNDK0:\=/!"
            @echo off
            (
                echo sdk.dir=!AndroidPathSDK!
                echo ndk.path=!AndroidPathNDK!
            ) > "%GradleLocalPropFile%"
        ) else (
            echo Environment variable ANDROID_NDK not set. Unable to create local.properties.
            goto :fail
        )
    ) else (
        echo Environment variable ANDROID_SDK not set. Unable to create local.properties.
        goto :fail
    )
)

if "!QuietMode!"=="0" (
    set /p AndroidCheckingFlag="Would you like to set a specific SDK version (default: no)? (y/n) > "
    if /i "!AndroidCheckingFlag!"=="y" (
        set /p BuildToolsVersion="Please set build-tools version (e.g. 32.0.0) > "
        set /p TargetSdkVersion="Please set target SDK version (e.g. 32) > "
        set /p MinimumSdkVersion="Please set minimum SDK version (e.g. 21) > "
        @echo off
        (
            echo gradle.ext.buildToolsVersion = '!BuildToolsVersion!'
            echo gradle.ext.sdkVersion = !TargetSdkVersion!
            echo gradle.ext.minSdkVersion = !MinimumSdkVersion!
            echo gradle.ext.targetSdkVersion = !TargetSdkVersion!
            echo gradle.ext.libDistributionRoot = '../build'
            echo include ':thirdparty'
            echo include ':sdl2'
            echo include ':osg'
            echo include ':osgverse'
            echo include ':app'
        ) > "%GradleSettingsFile%"
    )
) else (
    rem TODO: auto check and create %GradleSettingsFile%?
    echo "Ignore creation of %GradleSettingsFile%..."
)

cd %CurrentDir%\android
gradle assemble%AndroidBuildType% -Pabi=%AndroidAbi%
:: adb install -r android\app\build\outputs\apk\debug\app-debug.apk
:: adb logcat -s osgVerse SDL

:fail
set BuildExitCode=1
goto exit
:exit
:: Capture the build result before endlocal: endlocal resets errorlevel to 0,
:: which would otherwise make a failed build look successful to the caller.
if "!BuildExitCode!"=="0" if not "!errorlevel!"=="0" set BuildExitCode=!errorlevel!
if not !BuildExitCode!==0 (
    echo Last error = !BuildExitCode!
    if not defined OSGVERSE_NO_PAUSE pause
)
cd %CurrentDir%

:: Reset some OpenSceneGraph source code
if "!SourceCodePatched!"=="1" (
    echo *** Automatically unpatching source code...
    %SedEXE% -i.bak "s/TARGET_EXTERNAL_LIBRARIES ${PNG_LIBRARY} ${FREETYPE_LIBRARIES}/TARGET_EXTERNAL_LIBRARIES ${FREETYPE_LIBRARIES}/g" "%OpenSceneGraphRoot%\src\osgPlugins\freetype\CMakeLists.txt"
    %SedEXE% -i.bak "s/SET(TARGET_LIBRARIES_VARS FREETYPE_LIBRARY PNG_LIBRARY)/SET(TARGET_LIBRARIES_VARS FREETYPE_LIBRARY )/g" "%OpenSceneGraphRoot%\src\osgPlugins\freetype\CMakeLists.txt"
    %SedEXE% -i.bak "s/ADD_PLUGIN_DIRECTORY(#cfg)/#ADD_PLUGIN_DIRECTORY(cfg)/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/ADD_PLUGIN_DIRECTORY(#obj)/#ADD_PLUGIN_DIRECTORY(obj)/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/ADD_PLUGIN_DIRECTORY(#ffmpeg)/#ADD_PLUGIN_DIRECTORY(ffmpeg)/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/TIFF_FOUND/TIFF_FOUND AND OSG_CPP_EXCEPTIONS_AVAILABLE/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/PNG_FOUND/PNG_FOUND AND OSG_CPP_EXCEPTIONS_AVAILABLE/g" "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
    %SedEXE% -i.bak "s/IF(WIN32 AND NOT ANDROID AND NOT \"${OSG_WINDOWING_SYSTEM}\" STREQUAL \"None\")/IF(WIN32 AND NOT ANDROID)/g" "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt"
    if "!PatchedOldPolicies!"=="1" (
        %SedEXE% -i.bak "s/cmake_policy(SET CMP0008 NEW)/cmake_policy(SET CMP0008 OLD)/g" "%OpenSceneGraphRoot%\CMakeLists.txt"
        %SedEXE% -i.bak "s/cmake_policy(SET CMP0020 NEW)/cmake_policy(SET CMP0020 OLD)/g" "%OpenSceneGraphRoot%\CMakeLists.txt"
    )
    %SedEXE% -i.bak "s/#ANDROID_3RD_PARTY(#)/ANDROID_3RD_PARTY()/g" "%OpenSceneGraphRoot%\CMakeLists.txt"
    if "!PatchedOsgTypes!"=="1" (
        %SedEXE% -i.bak "s/#if defined(_MSC_VER) \&\& _MSC_VER < 1600/#ifdef _MSC_VER/g" "%OpenSceneGraphRoot%\include\osg\Types"
    )
    if "!PatchedOsgaSeekpos!"=="1" (
        %SedEXE% -i.bak "/#if (defined(_CPPLIB_VER) \&\& defined(_MSC_VER) \&\& _MSC_VER > 1914)/,+1d" "%OpenSceneGraphRoot%\src\osgPlugins\osga\OSGA_Archive.cpp"
        %SedEXE% -i.bak "s@#elif defined(_CPPLIB_VER)//newer Dinkumware(eg: one included with VC++ 2003,2005)@#if defined(_CPPLIB_VER)//newer Dinkumware(eg: one included with VC++ 2003,2005)@g" "%OpenSceneGraphRoot%\src\osgPlugins\osga\OSGA_Archive.cpp"
    )
    if "!PatchedOsgViewerConfig!"=="1" (
        %SedEXE% -i.bak "/FILE(GLOB CONFIG_HEADER_FILES/d" "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt"
        %SedEXE% -i.bak "s/FOREACH(HEADERFILE ${TARGET_H_NO_MODULE_INSTALL} ${CONFIG_HEADER_FILES})/FOREACH(HEADERFILE ${TARGET_H_NO_MODULE_INSTALL})/" "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt"
    )
    %SedEXE% -i.bak "s#NULL;\/\/dlopen\/\/(#dlopen(#g" "%OpenSceneGraphRoot%\src\osgDB\DynamicLibrary.cpp"
    %SedEXE% -i.bak "s#;\/\/glTexParameterf(target, \/\/GL_TEXTURE_LOD_BIAS, _lodbias)#glTexParameterf(target, GL_TEXTURE_LOD_BIAS, _lodbias)#g" "%OpenSceneGraphRoot%\src\osg\Texture.cpp"
    %SedEXE% -i.bak "s#osg::maximum#std::max#g" "%OpenSceneGraphRoot%\src\osg\Texture.cpp"
    %SedEXE% -i.bak "s#isTexture2DArraySupported = isTexture3DSupported;\/\/validContext#isTexture2DArraySupported = validContext#g" "%OpenSceneGraphRoot%\src\osg\GLExtensions.cpp"

    if "!BuildMode!"=="6" (
        %SedEXE% -i.bak "s/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_TESTCANCEL)/ADD_DEFINITIONS(-DHAVE_PTHREAD_TESTCANCEL)/g" "%OpenSceneGraphRoot%\src\OpenThreads\pthreads\CMakeLists.txt"
        %SedEXE% -i.bak "s/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_CANCEL)/ADD_DEFINITIONS(-DHAVE_PTHREAD_CANCEL)/g" "%OpenSceneGraphRoot%\src\OpenThreads\pthreads\CMakeLists.txt"
        %SedEXE% -i.bak "s/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_SETCANCELSTATE)/ADD_DEFINITIONS(-DHAVE_PTHREAD_SETCANCELSTATE)/g" "%OpenSceneGraphRoot%\src\OpenThreads\pthreads\CMakeLists.txt"
        %SedEXE% -i.bak "0,/#if defined(__APPLE__) || defined(__OHOS__)/s//#if defined(__APPLE__)/" "%CurrentDir%\helpers\bim_reader\src\core\DoubleConvert.h"
    )
    call :KeepOsgFileTimes
)
echo Quited.
endlocal & exit /b %BuildExitCode%

:: Remove a CMake cache that was generated by a different Visual Studio version.
:: Keeping it makes cmake fail with "generator does not match" and leaves stale
:: .vcxproj files behind, which then fail with missing standard headers.
:CleanStaleCmakeCache
set CleanCacheDir=%~1
if not exist "!CleanCacheDir!\CMakeCache.txt" exit /b 0
findstr /b /c:"CMAKE_GENERATOR:INTERNAL=%CMAKE_GENERATOR%" "!CleanCacheDir!\CMakeCache.txt" >nul 2>&1
if !errorlevel!==0 exit /b 0
echo Removing stale CMake cache in !CleanCacheDir! (generator is %CMAKE_GENERATOR%)
del /q "!CleanCacheDir!\CMakeCache.txt" >nul 2>&1
if exist "!CleanCacheDir!\CMakeFiles\" rd /s /q "!CleanCacheDir!\CMakeFiles" >nul 2>&1
exit /b 0

:: Keep the original timestamp of a file after it has been rewritten by sed, using
:: the ".bak" copy created by sed. A file that is not patched (or kept) is ignored.
:KeepFileTime
set KeepTimeFile=%~1
set KeepTimeBak=%~1.bak
if not exist "!KeepTimeFile!" exit /b 0
if not exist "!KeepTimeBak!" exit /b 0
if not "!UsePowerShellForTime!"=="1" exit /b 0
powershell -NoProfile -Command "(Get-Item -LiteralPath '!KeepTimeFile!').LastWriteTime=(Get-Item -LiteralPath '!KeepTimeBak!').LastWriteTime" >nul 2>&1
exit /b 0

:: Get back the timestamps of every OpenSceneGraph file that may have been patched
:KeepOsgFileTimes
if not "!UsePowerShellForTime!"=="1" exit /b 0
call :KeepFileTime "%OpenSceneGraphRoot%\CMakeLists.txt"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgPlugins\CMakeLists.txt"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgPlugins\freetype\CMakeLists.txt"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgPlugins\tiff\CMakeLists.txt"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgPlugins\osga\OSGA_Archive.cpp"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgViewer\CMakeLists.txt"
call :KeepFileTime "%OpenSceneGraphRoot%\src\OpenThreads\pthreads\CMakeLists.txt"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgDB\FileUtils.cpp"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgDB\DynamicLibrary.cpp"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osgUtil\tristripper\include\detail\graph_array.h"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osg\Texture.cpp"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osg\Image.cpp"
call :KeepFileTime "%OpenSceneGraphRoot%\src\osg\GLExtensions.cpp"
call :KeepFileTime "%OpenSceneGraphRoot%\include\osg\Texture"
exit /b 0
