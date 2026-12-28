#!/usr/bin/env bash
# NOTE: this script uses bash-only 'read -p'; it must run under bash, not /bin/sh
# (dash). Keep the file in LF line endings so the shebang works on Linux/macOS.
CurrentDir=$(cd $(dirname $0); pwd)
CurrentSystem=$(uname)
CurrentKernel=$(uname -r)
CheckCmakeExe=$(command -v cmake)
CMakeExe=$(printf "cmake -DCMAKE_BUILD_TYPE=Release")
QuietMode=0
UsingWSL=0
UsingGles2=0
UseWasmOption=1
SkipCMakeConfig=0
SkipOsgBuild=0
VerseLibraryTargets="osgVerseDependency osgVerseAnimation osgVerseModeling
                     osgVerseReaderWriter osgVersePipeline osgVerseScript
                     osgVerseWrappers osgVerseUI osgVerseAI"

# Android related variables
GradleLocalPropFile=$CurrentDir/android/local.properties
GradleSettingsFile=$CurrentDir/android/settings.gradle
AndroidBuildType="Debug"    # Debug or Release: Gradle task and build result paths used by mode 5
AndroidAbi="arm64-v8a"      # passed to Gradle as -Pabi (ABI_FILTER in android/build.gradle)
Sdl2Version="release-2.24.0"  # tag cloned into ../SDL2 when it does not exist yet
AndroidDebugPostfix=""      # OSG appends 'd' to library names in Debug builds
if [ "$AndroidBuildType" = "Debug" ]; then
    AndroidDebugPostfix="d"
fi

# HarmonyOS related variables. HARMONY_CMD points at the command-line tools root
# (the folder containing sdk/default/openharmony/native). OHOS_ABI overrides the
# target architecture; arm64-v8a keeps the historical unsuffixed build dirs.
HarmonyCmd="$HARMONY_CMD"
if [ -z "$OHOS_ABI" ]; then
    OHOS_ABI="arm64-v8a"
fi
HarmonyAbi="$OHOS_ABI"
HarmonySuffix=""
if [ "$HarmonyAbi" != "arm64-v8a" ]; then
    HarmonySuffix="$HarmonyAbi"
fi
case "$HarmonyAbi" in
    arm64-v8a)    HarmonySysrootArch="aarch64-linux-ohos" ;;
    armeabi-v7a)  HarmonySysrootArch="arm-linux-ohos" ;;
    x86_64)       HarmonySysrootArch="x86_64-linux-ohos" ;;
    *)            HarmonySysrootArch="aarch64-linux-ohos" ;;
esac

MingwSystem=$(echo $CurrentSystem | grep "MINGW")
WslKernel=$(echo $CurrentKernel | grep "Microsoft")
if [ "$WslKernel" != "" ]; then
    echo "Using Windows subsystem for Linux..."
    UsingWSL=1
elif [ "$MingwSystem" != "" ]; then
    # Should install MinGW-CMake first: pacman -S mingw-w64-x86_64-cmake
    echo "Using MinGW system..."
    CMakeExe=$(printf 'cmake -DCYGWIN=ON -DCMAKE_BUILD_TYPE=Release')
fi

# macOS specifics: GLES is served by GoogleAngle (Metal backend), and the
# deployment target must match the architecture (arm64 starts at macOS 11.0)
PlatformMac=0
if [ "$CurrentSystem" = "Darwin" ]; then
    PlatformMac=1
fi
MacOsxArch=$(uname -m)
MacOsxDeploymentTarget="11.0"
AngleRoot=""       # GoogleAngle SDK path, e.g. /path/to/angle_sdk_mac

# Pre-build Checks
if [ "$CheckCmakeExe" = "" ]; then
    echo "CMake not found. Please run 'apt install cmake' (Linux) or 'brew install cmake' (macOS)."
    exit 1
fi

if [ ! -d "../OpenSceneGraph" ]; then
    git clone https://gitee.com/mirrors/OpenSceneGraph.git --depth 1 --branch OpenSceneGraph-3.6.5 ../OpenSceneGraph
    if [ ! -d "../OpenSceneGraph" ]; then
        echo "OSG source folder not found. Please download and unzip it in ../OpenSceneGraph."
        exit 1
    fi
fi

# Initialize osgVerse's own submodules (e.g. helpers/bim_reader and its nested
# third_party/flatbuffers, glm; CDT is vendored in-tree). Without these the BIM plugins fail with
# 'flatbuffers/flatbuffers.h: No such file or directory'.
if [ -f .gitmodules ] && [ -d .git ]; then
    echo "Initializing osgVerse submodules..."
    git submodule update --init --recursive
fi

# Check for Emscripten/NDK location
QuietModeString="$1"
case "$QuietModeString" in
    "DEFAULT")   BuildMode="0"
                 QuietMode=1 ;;
    "CORE")      BuildMode="1"
                 QuietMode=1 ;;
    "GLES2")     BuildMode="2"
                 UsingGles2=1
                 QuietMode=1 ;;
    "GLES3")     BuildMode="2"
                 UsingGles2=0
                 QuietMode=1 ;;
    "WEBGL1")    BuildMode="3"
                 QuietMode=1 ;;
    "WEBGL2")    BuildMode="4"
                 QuietMode=1 ;;
    "ANDROID")   BuildMode="5"
                 QuietMode=1 ;;
    "HARMONY")   BuildMode="6"
                 QuietMode=1 ;;
    "WEBGPU")    BuildMode="7"
                 QuietMode=1 ;;
    "IOS")       BuildMode="8"
                 QuietMode=1 ;;
esac

if [ -z "$BuildMode" ]; then
    GlesRootArg="$1"
    EmsdkToolchain="$1/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake"
    AngleWasmRoot="$2"
else
    GlesRootArg="$2"
    EmsdkToolchain="$2/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake"
    AngleWasmRoot="$3"  # WEBGPU takes the gles-on-webgpu wasm SDK as the 3rd argument
fi

if [ "$PlatformMac" = 1 ]; then
    # On macOS the GLES interface comes from a GoogleAngle SDK (include/ + lib/)
    if [ "$GlesRootArg" != "" ]; then
        AngleRoot="$GlesRootArg"
    fi
    GLES_LibPath="$AngleRoot/lib/libGLESv2.dylib"
    EGL_LibPath="$AngleRoot/lib/libEGL.dylib"
else
    GLES_LibPath="$GlesRootArg/libGLESv2.so"
    EGL_LibPath="$GlesRootArg/libEGL.so"
fi

# Select how to compile
if [ "$QuietMode" = 0 ]; then
    if [ "$PlatformMac" = 1 ]; then
        echo "
        How do you like to compile OSG and osgVerse?
        -----------------------------------
        Please Select:

        0. Desktop / OpenGL ES 3 (GoogleAngle to Metal)
        1. IOS / OpenGL ES 3
        2. Desktop / OpenGL Compatible Mode (native, deprecated)
        3. WASM / WebGL 1.0
        4. WASM / WebGL 2.0 (optional with osgEarth)
        5. Android / OpenGLES 3
        6. Harmony / OpenGLES 3
        7. WASM / WebGPU (with gles-on-webgpu)
        q. Quit
        -----------------------------------"
        read -p "Enter selection [0-7] > " MenuSelection
        case "$MenuSelection" in
            0)  BuildMode="2" ;;    # GoogleAngle based desktop GLES3
            1)  BuildMode="8" ;;    # IOS GLES3
            2)  BuildMode="0" ;;    # native OpenGL compatible mode (deprecated by Apple)
            q)  exit 0 ;;
            *)  BuildMode="$MenuSelection" ;;
        esac

        # The desktop GLES mode needs the GoogleAngle SDK location
        if [ "$BuildMode" = '2' ] && [ ! -f "$AngleRoot/include/GLES3/gl3.h" ]; then
            read -p "Please input the GoogleAngle SDK path (contains include/ and lib/) > " AngleRoot
            GLES_LibPath="$AngleRoot/lib/libGLESv2.dylib"
            EGL_LibPath="$AngleRoot/lib/libEGL.dylib"
        fi
    else
        echo "
        How do you like to compile OSG and osgVerse?
        -----------------------------------
        Please Select:

        0. Desktop / OpenGL Compatible Mode
        1. Desktop / OpenGL Core Mode
        2. Desktop / OpenGL ES
        3. WASM / WebGL 1.0
        4. WASM / WebGL 2.0 (optional with osgEarth)
        5. Android / OpenGLES 3
        6. Harmony / OpenGLES 3
        7. WASM / WebGPU (with gles-on-webgpu)
        q. Quit
        -----------------------------------"
        read -p "Enter selection [0-7] > " BuildMode
    fi
fi

case "$BuildMode" in
    1)  echo "OpenGL Core Mode."
        if [ "$PlatformMac" = 1 ]; then
            BuildResultChecker=build/sdk_core/lib/libosgViewer.dylib
        else
            BuildResultChecker=build/sdk_core/bin/osgviewer
        fi
        CMakeResultChecker=build/osg_core/CMakeCache.txt
        ;;
    2)  echo "OpenGL ES Mode."
        if [ "$PlatformMac" = 1 ]; then
            BuildResultChecker=build/sdk_es/lib/libosgViewer.dylib
        else
            BuildResultChecker=build/sdk_es/bin/osgviewer
        fi
        CMakeResultChecker=build/osg_es/CMakeCache.txt
        ;;
    3)  echo "WebAssembly WebGL 1."
        BuildResultChecker=build/sdk_wasm/lib/libosgViewer.a
        CMakeResultChecker=build/osg_wasm/CMakeCache.txt
        ;;
    4)  echo "WebAssembly WebGL 2."
        BuildResultChecker=build/sdk_wasm2/lib/libosgViewer.a
        CMakeResultChecker=build/osg_wasm2/CMakeCache.txt
        ;;
    5)  echo "Android GLES 3."
        BuildResultChecker=build/osg_android/${AndroidBuildType}/${AndroidAbi}/lib/libosgViewer${AndroidDebugPostfix}.a
        CMakeResultChecker=build/osg_android/CMakeCache.txt
        ;;
    6)  echo "Harmony / OpenGLES 3 (ABI: $HarmonyAbi)."
        BuildResultChecker=build/sdk_harmony${HarmonySuffix}/lib/libosgViewer.so
        CMakeResultChecker=build/osg_harmony${HarmonySuffix}/CMakeCache.txt
        ;;
    7)  echo "WebAssembly WebGPU (Experimental)."
        BuildResultChecker=build/sdk_wasm_webgpu/lib/libosgViewer.a
        CMakeResultChecker=build/osg_webgpu/CMakeCache.txt
        ;;
    8)  echo "IOS GLES 3 (Experimental)."
        BuildResultChecker=build/sdk_ios/lib/libosgViewer.a
        CMakeResultChecker=build/osg_ios/CMakeCache.txt
        ;;
    q)  exit 0
        ;;
    *)  echo "OpenGL Compatible Mode."
        if [ "$PlatformMac" = 1 ]; then
            BuildResultChecker=build/sdk/lib/libosgViewer.dylib
        else
            BuildResultChecker=build/sdk/bin/osgviewer
        fi
        CMakeResultChecker=build/osg_def/CMakeCache.txt
        ;;
esac

if [ "$BuildMode" = '2' ]; then
    # GLES toolchain
    if [ "$PlatformMac" = 1 ]; then
        # macOS: GoogleAngle SDK with Metal backend
        if [ ! -f "$AngleRoot/include/GLES3/gl3.h" ] || [ ! -f "$AngleRoot/include/EGL/eglext_angle.h" ] || \
           [ ! -f "$GLES_LibPath" ] || [ ! -f "$EGL_LibPath" ]; then
            echo "GoogleAngle SDK not found. Please run as follows:"
            echo "  ./Setup.sh GLES3 <your_path_of_GoogleAngle_SDK>"
            echo "  e.g. ./Setup.sh GLES3 /Users/$(whoami)/Projects/angle_sdk_mac"
            exit 1
        fi

        # Apple Silicon and Intel binaries can not be mixed
        case " $(lipo -archs "$GLES_LibPath" 2>/dev/null) " in
            *" $MacOsxArch "*) ;;
            *)  echo "Error: GoogleAngle libraries are built for '$(lipo -archs "$GLES_LibPath" 2>/dev/null)',"
                echo "       but this Mac is '$MacOsxArch'. Please use a matching GoogleAngle SDK."
                exit 1
                ;;
        esac

        # SDL2 provides the native window and its CAMetalLayer used by the EGL surface
        Sdl2Root=$(command -v brew >/dev/null 2>&1 && brew --prefix sdl2 2>/dev/null)
        if [ ! -f "$Sdl2Root/include/SDL2/SDL.h" ] && command -v pkg-config >/dev/null 2>&1; then
            Sdl2Root=$(pkg-config --variable=prefix sdl2 2>/dev/null)
        fi
        Sdl2CandidateList="$Sdl2Root /opt/homebrew/opt/sdl2 /usr/local/opt/sdl2"
        Sdl2Root=""
        for Sdl2Candidate in $Sdl2CandidateList; do
            if [ -f "$Sdl2Candidate/include/SDL2/SDL.h" ] && [ -f "$Sdl2Candidate/lib/libSDL2main.a" ]; then
                Sdl2Root="$Sdl2Candidate"
                break
            fi
        done
        if [ "$Sdl2Root" = "" ]; then
            echo "SDL2 not found. Please install it first: brew install sdl2"
            exit 1
        fi
        SDL2_IncludeDir="$Sdl2Root/include/SDL2"
        SDL2_LibDir="$Sdl2Root/lib"
        echo "SDL2 found: $Sdl2Root"
    elif [ ! -f "$GLES_LibPath" ] || [ ! -f "$EGL_LibPath" ]; then
        echo "libEGL.so or libGLESv2.so not found. Please run as follows: ./Setup.sh <path_of_libEGL>"
        exit 1
    fi
elif [ "$BuildMode" = '3' ] || [ "$BuildMode" = '4' ] || [ "$BuildMode" = '7' ]; then
    # WASM toolchain
    if [ ! -f "$EmsdkToolchain" ]; then
        echo "Emscripten.cmake not found. Please run as follows: ./Setup.sh <your_path>/emsdk/"
        exit 1
    fi

    if [ "$BuildMode" = '7' ] && [ ! -f "$AngleWasmRoot/include/GLES3/gl3.h" ]; then
        echo "gles-on-webgpu SDK not found. Please run as follows:"
        echo "  ./Setup.sh WEBGPU <your_path>/emsdk <your_path>/angle-wasm-sdk"
        exit 1
    fi
elif [ "$BuildMode" = '8' ]; then
    # IOS toolchain
    if [ "$PlatformMac" != 1 ]; then
        echo "IOS builds are only supported on macOS with Xcode installed."
        exit 1
    fi

    IosSdkPath=$(xcrun --sdk iphoneos --show-sdk-path 2>/dev/null)
    IosSdkVersion=$(xcrun --sdk iphoneos --show-sdk-version 2>/dev/null)
    if [ "$IosSdkPath" = "" ] || [ ! -d "$IosSdkPath" ]; then
        echo "iPhoneOS SDK not found. Please install Xcode first."
        exit 1
    fi

    # OpenSceneGraph locates the iOS SDK with an Xcode.app path built from
    # IPHONE_DEVROOT (hardcoded to /Applications) and the SDK version string
    if [ ! -d "/Applications/Xcode.app/Contents/Developer/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS${IosSdkVersion}.sdk" ]; then
        echo "OpenSceneGraph expects the iPhoneOS SDK at:"
        echo "  /Applications/Xcode.app/Contents/Developer/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS${IosSdkVersion}.sdk"
        echo "but it was not found (current Xcode: $(xcode-select -p))."
        exit 1
    fi
    echo "IOS toolchain will use: $IosSdkPath"
elif [ "$BuildMode" = '5' ]; then
    # Android toolchain: Gradle 8.5 with AGP 7.4.2 only accepts JDK 11 or 17,
    # so automatically pick a usable one instead of relying on the default java
    AndroidJavaHome=""
    JavaFoundVersions=""
    JavaCandidateList="$JAVA_HOME/bin/java"
    for JavaRootDir in /usr/lib/jvm /usr/java /opt/java /opt/jdk \
                        "$HOME/.sdkman/candidates/java" "$HOME/.jdks" \
                        /Library/Java/JavaVirtualMachines; do
        if [ -d "$JavaRootDir" ]; then
            for JavaSubDir in "$JavaRootDir"/*; do
                for JavaHomeDir in "$JavaSubDir" "$JavaSubDir/Contents/Home"; do
                    if [ -x "$JavaHomeDir/bin/java" ]; then
                        JavaCandidateList="$JavaCandidateList $JavaHomeDir/bin/java"
                    fi
                done
            done
        fi
    done
    JavaCandidateList="$JavaCandidateList $(command -v java)"

    for JavaCandidate in $JavaCandidateList; do
        if [ ! -x "$JavaCandidate" ]; then
            continue
        fi

        JavaVersionInfo=$("$JavaCandidate" -version 2>&1 | head -n 1)
        JavaMajorVersion=$(echo "$JavaVersionInfo" | sed -n 's/.*version "\([0-9][0-9]*\)[.\"].*/\1/p')
        if [ "$JavaMajorVersion" = "1" ]; then
            JavaMajorVersion=$(echo "$JavaVersionInfo" | sed -n 's/.*version "1\.\([0-9][0-9]*\).*/\1/p')
        fi
        JavaFoundVersions="$JavaFoundVersions $JavaMajorVersion"

        if [ "$JavaMajorVersion" = "17" ]; then
            AndroidJavaHome=$(cd "$(dirname "$JavaCandidate")/.." && pwd)
            break
        elif [ "$JavaMajorVersion" = "11" ] && [ "$AndroidJavaHome" = "" ]; then
            # JDK 11 works as well, but keep looking for a preferred JDK 17
            AndroidJavaHome=$(cd "$(dirname "$JavaCandidate")/.." && pwd)
        fi
    done

    if [ "$AndroidJavaHome" = "" ]; then
        echo "No usable JDK found for the Android build. Gradle 8.5 with AGP 7.4.2"
        echo "requires JDK 11 or 17, but only found these versions: $JavaFoundVersions"
        echo "Please install JDK 17 and try again."
        exit 1
    fi

    JAVA_HOME=$AndroidJavaHome
    export JAVA_HOME
    PATH="$JAVA_HOME/bin:$PATH"
    export PATH
    echo "Android toolchain will use JDK: $JAVA_HOME"

    # Fetch SDL2 in the same way as OpenSceneGraph above when it is not there yet.
    # The sources come with both the native library and the Java classes used by
    # the Android application, which therefore always share one version
    if [ ! -d "../SDL2" ]; then
        echo "SDL2 source folder not found. Cloning $Sdl2Version in ../SDL2..."
        git clone --depth 1 --branch $Sdl2Version \
            https://github.com/libsdl-org/SDL.git ../SDL2
        if [ ! -d "../SDL2" ]; then
            echo "SDL2 source folder not found. Please download and unzip it in ../SDL2."
            exit 1
        fi
    fi

    # Migrate the deprecated ndk.dir entry to ndk.path (read by gradle.ext.ndkPath)
    if [ -f "$GradleLocalPropFile" ] && grep -q '^ndk\.dir=' "$GradleLocalPropFile"; then
        # BSD sed (macOS) requires an attached suffix after -i, GNU sed accepts both forms
        sed -i.bak 's/^ndk\.dir=/ndk.path=/' "$GradleLocalPropFile" && rm -f "$GradleLocalPropFile.bak"
        echo "Replaced deprecated ndk.dir with ndk.path in local.properties..."
    fi

    if [ ! -f "$GradleLocalPropFile" ]; then
        if [ ! -n "$ANDROID_SDK" ]; then
            echo "Environment variable ANDROID_SDK not set. Unable to create local.properties."
            exit 1
        fi

        if [ ! -n "$ANDROID_NDK" ]; then
            echo "Environment variable ANDROID_NDK not set. Unable to create local.properties."
            exit 1
        fi

        cat > $GradleLocalPropFile <<EOF
sdk.dir=$ANDROID_SDK
ndk.path=$ANDROID_NDK
EOF

        if [ "$QuietMode" = 0 ]; then
            read -p "Would you like to set a specific SDK version (default: no)? (y/n) " AndroidCheckingFlag
            if [ "$AndroidCheckingFlag" = 'y' ]; then
                read -p "Please set build-tools version (e.g. 32.0.0) > " BuildToolsVersion
                read -p "Please set target SDK version (e.g. 32) > " TargetSdkVersion
                read -p "Please set minimum SDK version (e.g. 21) > " MinimumSdkVersion
                cat > $GradleSettingsFile <<EOF
gradle.ext.buildToolsVersion = '$BuildToolsVersion'
gradle.ext.sdkVersion = $TargetSdkVersion
gradle.ext.minSdkVersion = $MinimumSdkVersion
gradle.ext.targetSdkVersion = $TargetSdkVersion
gradle.ext.libDistributionRoot = '../build'
include ':thirdparty'
include ':sdl2'
include ':osg'
include ':osgverse'
include ':app'
EOF
           fi
        else
            # TODO: auto check and create $GradleSettingsFile?
            echo "Ignore creation of $GradleSettingsFile..."
        fi
    fi
elif [ "$BuildMode" = '6' ]; then
    # HarmonyOS toolchain: HARMONY_CMD must point at the command-line tools root
    if [ -z "$HarmonyCmd" ] || [ ! -d "$HarmonyCmd" ]; then
        echo "HARMONY_CMD not set or folder not found. Please download HarmonyCmd-26.x.x and"
        echo "set it to the folder containing sdk/default/openharmony/native, e.g.:"
        echo "  export HARMONY_CMD=/path/to/harmony-cmdline"
        exit 1
    fi
    HarmonyToolchain="$HarmonyCmd/sdk/default/openharmony/native/build/cmake/ohos.toolchain.cmake"
    if [ ! -f "$HarmonyToolchain" ]; then
        echo "OHOS toolchain not found: $HarmonyToolchain"
        exit 1
    fi
    # Prefer the CMake bundled with the command-line tools (matches the NDK)
    HarmonyCMakeBin="$HarmonyCmd/sdk/default/openharmony/native/build-tools/cmake/bin"
    if [ -d "$HarmonyCMakeBin" ]; then
        PATH="$HarmonyCMakeBin:$PATH"
        export PATH
    fi
    HarmonyLibDir="$HarmonyCmd/sdk/default/openharmony/native/sysroot/usr/lib/$HarmonySysrootArch"
    GLES_LibPath="$HarmonyLibDir/libGLESv3.so"
    EGL_LibPath="$HarmonyLibDir/libEGL.so"
    echo "Harmony toolchain will use ABI: $HarmonyAbi ($HarmonySysrootArch)"
fi

# Check if CMake is already configured, or OSG is already built
if [ -f "$CurrentDir/$BuildResultChecker" ]; then
    if [ "$QuietMode" = 0 ]; then
        read -p "Would you like to use current OSG built (default: yes)? (y/n) > " RebuildFlag
        if [ "$RebuildFlag" = 'n' ]; then
            SkipOsgBuild=0
        else
            SkipOsgBuild=1
        fi
    else
        SkipOsgBuild=1
    fi
fi

if [ "$SkipOsgBuild" = 0 ]; then
    if [ "$BuildMode" = '2' ]; then
        read -p "Would you like to compile GLES2 version (default: GLES3)? (y/n) > " Gles2Flag
        if [ "$Gles2Flag" = 'y' ]; then
            UsingGles2=1
        fi
    fi
fi

echo "*** Building 3rdparty libraries..."
if [ ! -d "$CurrentDir/build" ]; then
    mkdir $CurrentDir/build
fi

# Compile 3rdparty libraries
ThirdPartyBuildDir="$CurrentDir/build/3rdparty"
if [ "$BuildMode" = '6' ]; then
    # HarmonyOS: 3rdparty is cross-compiled with the OHOS toolchain
    ThirdPartyBuildDir="$CurrentDir/build/3rdparty_harmony${HarmonySuffix}"
    if [ ! -d "$ThirdPartyBuildDir" ]; then
        mkdir -p "$ThirdPartyBuildDir"
    fi
    if [ "$SkipOsgBuild" = 0 ]; then
        cd "$ThirdPartyBuildDir" || exit 1
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe -DCMAKE_TOOLCHAIN_FILE="$HarmonyToolchain" \
                -DOHOS_ARCH="$HarmonyAbi" "$CurrentDir/helpers/toolchain_builder" || exit 1
        fi
        cmake --build . -j8 || exit 1
    fi
elif [ "$BuildMode" = '3' ] || [ "$BuildMode" = '4' ] || [ "$BuildMode" = '7' ]; then
    if [ "$QuietMode" = 0 ] && [ "$BuildMode" != '7' ]; then
        read -p "Would you like to use WASM 64bit (experimental, default: no)? (y/n) > " Wasm64Flag
        if [ "$Wasm64Flag" = 'y' ]; then
            UseWasmOption=2
        fi
    fi

    # WASM toolchain
    ThirdPartyBuildDir="$CurrentDir/build/3rdparty_wasm"
    if [ ! -d "$ThirdPartyBuildDir" ]; then
        mkdir $ThirdPartyBuildDir
    fi

    if [ "$SkipOsgBuild" = 0 ]; then
        cd $ThirdPartyBuildDir
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe -DCMAKE_TOOLCHAIN_FILE="$EmsdkToolchain" -DUSE_WASM_OPTIONS=$UseWasmOption $CurrentDir/helpers/toolchain_builder
        fi
        cmake --build . -j8 || exit 1
    fi

elif [ "$BuildMode" = '5' ]; then

    # Android toolchain
    echo "The compilation will be processed by Gradle..."

elif [ "$BuildMode" = '8' ]; then

    # IOS toolchain: the desktop third-party archives are compiled for the host
    # machine and can not be linked to ARM iOS binaries, so use the iOS SDK only
    echo "The compilation will use the IOS toolchain..."

else

    # Default toolchain for desktop builds
    if [ ! -d "$ThirdPartyBuildDir" ]; then
        mkdir $ThirdPartyBuildDir
    fi

    if [ "$SkipOsgBuild" = 0 ]; then
        cd $ThirdPartyBuildDir
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe $CurrentDir/helpers/toolchain_builder
        fi
        cmake --build . -j8 || exit 1
    fi

fi

# Generate 3rdparty options
if [ "$BuildMode" = '8' ]; then
    # IOS is cross-compiled: host static libraries would silently link for the
    # wrong platform, so only use what the iOS SDK provides
    ThirdDepOptions="-DVERSE_BUILD_3RDPARTIES=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5"
else
    # The bundled freetype always enables FT_CONFIG_OPTION_USE_PNG (and the system
    # zlib option), so its static archive references png_*/zlib symbols. Linux
    # tolerates undefined symbols in shared objects through lazy binding, but the
    # macOS and OHOS linkers refuse them, hence the freetype plug-in has to link
    # the bundled libpng and libzlib as well on those platforms
    FreetypeLibraries="$ThirdPartyBuildDir/freetype/libfreetype.a"
    if [ "$PlatformMac" = 1 ] || [ "$BuildMode" = '6' ]; then
        FreetypeLibraries="$FreetypeLibraries;$ThirdPartyBuildDir/png/libpng.a;$ThirdPartyBuildDir/zlib/libzlib.a"
    fi
    ThirdDepOptions="
        -DFREETYPE_INCLUDE_DIR_freetype2=$CurrentDir/helpers/toolchain_builder/freetype/include
        -DFREETYPE_INCLUDE_DIR_ft2build=$CurrentDir/helpers/toolchain_builder/freetype/include
        -DFREETYPE_LIBRARY_RELEASE=$FreetypeLibraries
        -DJPEG_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/jpeg
        -DJPEG_LIBRARY_RELEASE=$ThirdPartyBuildDir/jpeg/libjpeg.a
        -DPNG_PNG_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/png
        -DPNG_LIBRARY_RELEASE=$ThirdPartyBuildDir/png/libpng.a
        -DZLIB_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/zlib
        -DZLIB_LIBRARY_RELEASE=$ThirdPartyBuildDir/zlib/libzlib.a
        -DVERSE_BUILD_3RDPARTIES=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5"
    if [ "$BuildMode" = '3' ] || [ "$BuildMode" = '4' ] || [ "$BuildMode" = '7' ]; then
        if [ -e "$CurrentDir/../Dependencies/wasm/lib/libtiff.a" ]; then
            ThirdDepOptions="
                $ThirdDepOptions
                -DTIFF_INCLUDE_DIR=$CurrentDir/../Dependencies/wasm/include
                -DTIFF_LIBRARY_RELEASE=$CurrentDir/../Dependencies/wasm/lib/libtiff.a"
        fi
    else
        if [ -e "$ThirdPartyBuildDir/tiff/libtiff.a" ]; then
            # The bundled libtiff is static and includes its JPEG/ZIP codecs (tif_jpeg*.c,
            # tif_zip.c), so its jpeg_*/inflate_* symbols must be resolved by also linking
            # the bundled libjpeg (and libzlib on macOS, whose linker rejects unresolved
            # symbols in dylibs). Without it, OSG's tiff plugin is built with unresolved
            # symbols and fails to load at runtime
            TiffLibraries="$ThirdPartyBuildDir/tiff/libtiff.a;$ThirdPartyBuildDir/jpeg/libjpeg.a"
            if [ "$PlatformMac" = 1 ]; then
                TiffLibraries="$TiffLibraries;$ThirdPartyBuildDir/zlib/libzlib.a"
            fi
            ThirdDepOptions="
                $ThirdDepOptions
                -DTIFF_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/tiff;$ThirdPartyBuildDir/tiff
                -DTIFF_LIBRARY_RELEASE=$TiffLibraries"
        fi
    fi
fi

# Rewrite a source file in place while keeping its original timestamp, so that
# patching and unpatching never look like a source change to CMake/Ninja.
# Otherwise the modified timestamp would force a re-configure (and a recompile
# of every touched file) on the next run, even though the content is unchanged.
PatchFileSafely()
{
    PatchRule="$1"
    PatchPath="$2"
    if [ -f "$PatchPath" ]; then
        sed -i.bak "$PatchRule" "$PatchPath"
        if [ -f "$PatchPath.bak" ]; then
            touch -r "$PatchPath.bak" "$PatchPath"
        fi
    fi
}

# Fix some OpenSceneGraph compile errors
if [ "$SkipOsgBuild" = 0 ]; then
    echo "*** Automatically patching source code..."
    OpenSceneGraphRoot=$CurrentDir/../OpenSceneGraph
    PatchFileSafely 's/std::mem_fun_ref/std::mem_fn/g' "$OpenSceneGraphRoot/src/osgUtil/tristripper/include/detail/graph_array.h"
    PatchFileSafely 's/if defined(__ANDROID__)/if defined(__EMSCRIPTEN__) || defined(__ANDROID__)/g' "$OpenSceneGraphRoot/src/osgDB/FileUtils.cpp"
    PatchFileSafely 's/ADD_PLUGIN_DIRECTORY(cfg)/#ADD_PLUGIN_DIRECTORY(#cfg)/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    PatchFileSafely 's/ADD_PLUGIN_DIRECTORY(obj)/#ADD_PLUGIN_DIRECTORY(#obj)/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    PatchFileSafely 's/ADD_PLUGIN_DIRECTORY(ffmpeg)/#ADD_PLUGIN_DIRECTORY(#ffmpeg)/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    PatchFileSafely 's/TIFF_FOUND AND OSG_CPP_EXCEPTIONS_AVAILABLE/TIFF_FOUND/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    # PNG textures are embedded in .osgb files as inline files (Sponza.osgb has one). The
    # png plug-in itself guards all throw/catch with OSG_CPP_EXCEPTIONS_AVAILABLE, so it
    # builds fine when Emscripten disables exceptions.
    PatchFileSafely 's/PNG_FOUND AND OSG_CPP_EXCEPTIONS_AVAILABLE/PNG_FOUND/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    PatchFileSafely 's/ANDROID_3RD_PARTY()/#ANDROID_3RD_PARTY(#)/g' "$OpenSceneGraphRoot/CMakeLists.txt"

    # Fix OpenSceneGraph build warnings and errors
    if [ "$BuildMode" = '3' ] || [ "$BuildMode" = '4' ] || [ "$BuildMode" = '7' ]; then
        PatchFileSafely 's#dlopen(#NULL;\/\/dlopen\/\/(#g' "$OpenSceneGraphRoot/src/osgDB/DynamicLibrary.cpp"
    else
        PatchFileSafely 's#NULL;\/\/dlopen\/\/(#dlopen(#g' "$OpenSceneGraphRoot/src/osgDB/DynamicLibrary.cpp"
    fi
    PatchFileSafely 's/#ifndef GL_EXT_texture_compression_s3tc/#if !defined(GL_EXT_texture_compression_s3tc) || !defined(GL_EXT_texture_compression_s3tc_srgb)/g' "$OpenSceneGraphRoot/include/osg/Texture"
    PatchFileSafely 's#glTexParameterf(target, GL_TEXTURE_LOD_BIAS, _lodbias)#;\/\/glTexParameterf(target, \/\/GL_TEXTURE_LOD_BIAS, _lodbias)#g' "$OpenSceneGraphRoot/src/osg/Texture.cpp"
    PatchFileSafely 's#case(GL_HALF_FLOAT):#case GL_HALF_FLOAT: case 0x8D61:#g' "$OpenSceneGraphRoot/src/osg/Image.cpp"
    # Fix a static destruction order problem: an osg::GLExtensions object can outlive the static
    # per-context buffers it resets in its destructor. When the last reference is released by a
    # static destructor of another translation unit (the VertexArrayStates kept in ContextData),
    # the buffers may already be destroyed, and ~GLExtensions() then writes into freed memory.
    # This corrupts the heap at process exit: the crash surfaces in _dl_fini afterwards, e.g. a
    # SIGSEGV in the Moore Threads driver's teardown when the bloom / eye-adaptation stages are
    # enabled. Leaking a few kilobytes once removes the dependency on the destruction order.
    PatchFileSafely 's#static osg::buffered_object<ExtensionSet> s_glExtensionSetList;#static osg::buffered_object<ExtensionSet>\& s_glExtensionSetList = *new osg::buffered_object<ExtensionSet>;#g' "$OpenSceneGraphRoot/src/osg/GLExtensions.cpp"
    PatchFileSafely 's#static osg::buffered_object<std::string> s_glRendererList;#static osg::buffered_object<std::string>\& s_glRendererList = *new osg::buffered_object<std::string>;#g' "$OpenSceneGraphRoot/src/osg/GLExtensions.cpp"
    PatchFileSafely 's#static osg::buffered_value<int> s_glInitializedList;#static osg::buffered_value<int>\& s_glInitializedList = *new osg::buffered_value<int>;#g' "$OpenSceneGraphRoot/src/osg/GLExtensions.cpp"
    PatchFileSafely 's#static BufferedExtensions s_extensions;#static BufferedExtensions\& s_extensions = *new BufferedExtensions;#g' "$OpenSceneGraphRoot/src/osg/GLExtensions.cpp"
    if [ "$BuildMode" = '3' ] || [ "$BuildMode" = '4' ] || [ "$BuildMode" = '7' ]; then
        PatchFileSafely 's#isTexture2DArraySupported = validContext#isTexture2DArraySupported = isTexture3DSupported;\/\/validContext#g' "$OpenSceneGraphRoot/src/osg/GLExtensions.cpp"
    fi

    # Fix OpenHarmony compilation errors: the OHOS libc does not provide the
    # pthread cancel test macros used by OpenThreads, so comment them out.
    if [ "$BuildMode" = '6' ]; then
        PatchFileSafely 's/ADD_DEFINITIONS(-DHAVE_PTHREAD_TESTCANCEL)/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_TESTCANCEL)/g' "$OpenSceneGraphRoot/src/OpenThreads/pthreads/CMakeLists.txt"
        PatchFileSafely 's/ADD_DEFINITIONS(-DHAVE_PTHREAD_CANCEL)/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_CANCEL)/g' "$OpenSceneGraphRoot/src/OpenThreads/pthreads/CMakeLists.txt"
        PatchFileSafely 's/ADD_DEFINITIONS(-DHAVE_PTHREAD_SETCANCELSTATE)/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_SETCANCELSTATE)/g' "$OpenSceneGraphRoot/src/OpenThreads/pthreads/CMakeLists.txt"
    fi

    # OpenSceneGraph's Apple branch unconditionally resets OPENGL_INCLUDE_DIR and
    # OPENGL_gl_LIBRARY to the system OpenGL framework before FindOpenGL(), which
    # makes it impossible to use a GoogleAngle SDK on macOS. Comment out the two
    # UNSET lines so the ANGLE paths passed on the command line survive.
    # These patches are reverted in the unpatching section at the end of the script.
    if [ "$PlatformMac" = 1 ] && [ "$BuildMode" = '2' ]; then
        PatchFileSafely 's/^\([[:space:]]*\)UNSET(OPENGL_gl_LIBRARY CACHE)/\1#UNSET(OPENGL_gl_LIBRARY CACHE)/g' "$OpenSceneGraphRoot/CMakeLists.txt"
        PatchFileSafely 's/^\([[:space:]]*\)UNSET(OPENGL_INCLUDE_DIR CACHE)/\1#UNSET(OPENGL_INCLUDE_DIR CACHE)/g' "$OpenSceneGraphRoot/CMakeLists.txt"
    fi
fi

# OpenSceneGraph 3.6.x only checks OSG_GLES1/GLES2 in the Android branch of
# getGLExtensionFuncPtr(), so an OPENGL_PROFILE=GLES3 build leaves 'handle' undeclared.
# GLES3 symbols are exported by libGLESv2.so as well, so reuse the GLES2 branch.
# This must also be applied when the OSG build is skipped, because Gradle builds OSG from
# source through android/osg/CMakeLists.txt and may recompile it at any time.
if [ "$BuildMode" = '5' ]; then
    OpenSceneGraphRoot=$CurrentDir/../OpenSceneGraph
    PatchFileSafely 's/#elif defined(OSG_GLES2_AVAILABLE)$/#elif defined(OSG_GLES3_AVAILABLE) || defined(OSG_GLES2_AVAILABLE)/g' \
        "$OpenSceneGraphRoot/src/osg/GLExtensions.cpp"
fi

# bim_reader is a third-party submodule; patch it in place (and revert at the
# end) instead of committing to the submodule. OHOS libc++ has no floating-point
# std::from_chars, so parseDouble must use strtod there. This is needed for the
# osgVerse build even when the already-built OSG SDK makes SkipOsgBuild=1.
if [ "$BuildMode" = '6' ]; then
    BimDoubleConvert="$CurrentDir/helpers/bim_reader/src/core/DoubleConvert.h"
    if [ -f "$BimDoubleConvert" ] && ! grep -q "defined(__OHOS__)" "$BimDoubleConvert"; then
        # '0,/re/' limits the substitution to the first match (parseDouble) and
        # leaves formatDouble's identical __APPLE__ guard untouched.
        PatchFileSafely '0,/#if defined(__APPLE__)/s//#if defined(__APPLE__) || defined(__OHOS__)/' "$BimDoubleConvert"
    fi
fi

# Compile OpenSceneGraph
echo "*** Building OpenSceneGraph..."
if [ "$BuildMode" = '1' ]; then

    # OpenGL Core
    if [ ! -d "$CurrentDir/build/osg_core" ]; then
        mkdir $CurrentDir/build/osg_core
    fi

    ExtraOptions="
        -DCMAKE_INSTALL_RPATH=$CurrentDir/build/sdk_core/lib
        -DGLCORE_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/opengl
        -DOPENGL_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/opengl
        -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_core
        -DOPENGL_PROFILE=GLCORE"
    if [ "$SkipOsgBuild" = 0 ]; then
        cd $CurrentDir/build/osg_core
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe $ThirdDepOptions $ExtraOptions $OpenSceneGraphRoot
        fi
        cmake --build . -j8 --target install --config Release || exit 1
    fi

elif [ "$BuildMode" = '2' ]; then

    # OpenGL ES
    if [ ! -d "$CurrentDir/build/osg_es" ]; then
        mkdir $CurrentDir/build/osg_es
    fi

    if [ "$PlatformMac" = 1 ]; then
        # macOS: GoogleAngle provides GLES3 on top of Metal. Copy the dylibs to the
        # SDK folder first so that OSG and osgVerse always link the same copies.
        # The original files have './libXXX.dylib' install names, and arm64 refuses
        # to load modified-but-unsigned binaries, hence the -id and codesign steps
        mkdir -p "$CurrentDir/build/sdk_es/lib"
        for AngleLib in libEGL.dylib libGLESv2.dylib; do
            cp -f "$AngleRoot/lib/$AngleLib" "$CurrentDir/build/sdk_es/lib/$AngleLib" || exit 1
            install_name_tool -id "@rpath/$AngleLib" "$CurrentDir/build/sdk_es/lib/$AngleLib" || exit 1
            codesign -f -s - "$CurrentDir/build/sdk_es/lib/$AngleLib" || exit 1
        done

        if [ "$UsingGles2" = 0 ]; then
            AngleGlHeader="#include<GLES3/gl3.h>"
        else
            AngleGlHeader="#include<GLES2/gl2.h>"
        fi
        ExtraOptions="
            -DCMAKE_INSTALL_RPATH=$CurrentDir/build/sdk_es/lib
            -DCMAKE_INSTALL_NAME_DIR=@rpath
            -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_es
            -DCMAKE_OSX_ARCHITECTURES=$MacOsxArch
            -DCMAKE_OSX_DEPLOYMENT_TARGET=$MacOsxDeploymentTarget
            -DOPENGL_INCLUDE_DIR=$AngleRoot/include
            -DEGL_INCLUDE_DIR=$AngleRoot/include
            -DEGL_LIBRARY=$CurrentDir/build/sdk_es/lib/libEGL.dylib
            -DOPENGL_gl_LIBRARY=$CurrentDir/build/sdk_es/lib/libGLESv2.dylib
            -DOPENGL_HEADER1=$AngleGlHeader
            -DOPENGL_HEADER2=
            -DOSG_WINDOWING_SYSTEM=None"
        if [ "$SkipOsgBuild" = 0 ]; then
            cd $CurrentDir/build/osg_es
            if [ "$SkipCMakeConfig" = 0 ]; then
                if [ "$UsingGles2" = 0 ]; then
                    $CMakeExe $ThirdDepOptions $ExtraOptions -DOPENGL_PROFILE=GLES3 $OpenSceneGraphRoot
                else
                    $CMakeExe $ThirdDepOptions $ExtraOptions -DOPENGL_PROFILE=GLES2 $OpenSceneGraphRoot
                fi
            fi
            cmake --build . -j8 --target install --config Release || exit 1
        fi
    else
        ExtraOptions="
            -DCMAKE_INSTALL_RPATH=$CurrentDir/build/sdk_es/lib
            -DOPENGL_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/opengl
            -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_es
            -DEGL_LIBRARY=$EGL_LibPath -DOPENGL_gl_LIBRARY=$GLES_LibPath
            -DOSG_WINDOWING_SYSTEM=None"
        if [ "$SkipOsgBuild" = 0 ]; then
            cd $CurrentDir/build/osg_es
            if [ "$SkipCMakeConfig" = 0 ]; then
                if [ "$UsingGles2" = 0 ]; then
                    $CMakeExe $ThirdDepOptions $ExtraOptions -DOPENGL_PROFILE=GLES3 $OpenSceneGraphRoot
                else
                    $CMakeExe $ThirdDepOptions $ExtraOptions -DOPENGL_PROFILE=GLES2 $OpenSceneGraphRoot
                fi
            fi
            cmake --build . -j8 --target install --config Release || exit 1
        fi
    fi

elif [ "$BuildMode" = '3' ]; then

    # WASM toolchain (WebGL 1)
    if [ ! -d "$CurrentDir/build/osg_wasm" ]; then
        mkdir $CurrentDir/build/osg_wasm
    fi

    ExtraOptions="
        -DCMAKE_TOOLCHAIN_FILE="$EmsdkToolchain"
        -DCMAKE_INCLUDE_PATH=$CurrentDir/helpers/toolchain_builder/opengl
        -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_wasm
        -DUSE_WASM_OPTIONS=$UseWasmOption
        -DOSG_SOURCE_DIR=$OpenSceneGraphRoot
        -DOSG_BUILD_DIR=$CurrentDir/build/osg_wasm/osg"
    if [ "$SkipOsgBuild" = 0 ]; then
        cd $CurrentDir/build/osg_wasm
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe $ThirdDepOptions $ExtraOptions $CurrentDir/helpers/osg_builder/wasm
        fi
        cmake --build . -j8 --target install --config Release || exit 1
    fi

elif [ "$BuildMode" = '4' ]; then

    # WASM toolchain (WebGL 2)
    if [ ! -d "$CurrentDir/build/osg_wasm2" ]; then
        mkdir $CurrentDir/build/osg_wasm2
    fi

    ExtraOptions="
        -DCMAKE_TOOLCHAIN_FILE="$EmsdkToolchain"
        -DCMAKE_INCLUDE_PATH=$CurrentDir/helpers/toolchain_builder/opengl
        -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_wasm2
        -DUSE_WASM_OPTIONS=$UseWasmOption
        -DOSG_SOURCE_DIR=$OpenSceneGraphRoot
        -DOSG_BUILD_DIR=$CurrentDir/build/osg_wasm2/osg"
    if [ "$SkipOsgBuild" = 0 ]; then
        cd $CurrentDir/build/osg_wasm2
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe $ThirdDepOptions $ExtraOptions $CurrentDir/helpers/osg_builder/wasm2
        fi
        cmake --build . -j8 --target install --config Release || exit 1
    fi

elif [ "$BuildMode" = '5' ]; then

    # Android toolchain
    echo "The compilation will be processed by Gradle..."

elif [ "$BuildMode" = '6' ]; then

    # HarmonyOS toolchain: OpenGLES 3 (OHOS sysroot)
    if [ ! -d "$CurrentDir/build/osg_harmony${HarmonySuffix}" ]; then
        mkdir -p "$CurrentDir/build/osg_harmony${HarmonySuffix}"
    fi

    ExtraOptions="
        -DCMAKE_TOOLCHAIN_FILE=$HarmonyToolchain
        -DOHOS_ARCH=$HarmonyAbi
        -DOSG_WINDOWING_SYSTEM=None
        -DOPENGL_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/opengl;$CurrentDir/helpers/osg_builder/ohos
        -DEGL_LIBRARY=$EGL_LibPath -DOPENGL_gl_LIBRARY=$GLES_LibPath
        -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_harmony${HarmonySuffix}
        -D_OPENTHREADS_ATOMIC_USE_GCC_BUILTINS_EXITCODE=\"0\""
    if [ "$SkipOsgBuild" = 0 ]; then
        cd "$CurrentDir/build/osg_harmony${HarmonySuffix}" || exit 1
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe $ThirdDepOptions $ExtraOptions -DOPENGL_PROFILE=GLES3 "$OpenSceneGraphRoot" || exit 1
        fi
        cmake --build . -j8 --target install --config Release || exit 1
    fi

elif [ "$BuildMode" = '7' ]; then

    # WASM toolchain (WebGPU, with GLES 3 served by gles-on-webgpu)
    if [ ! -d "$CurrentDir/build/osg_webgpu" ]; then
        mkdir $CurrentDir/build/osg_webgpu
    fi

    # No GL emulation flags here: every gl*() call must resolve to gles-on-webgpu
    ExtraOptions="
        -DCMAKE_TOOLCHAIN_FILE="$EmsdkToolchain"
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
        -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_wasm_webgpu
        -DOSG_SOURCE_DIR=$OpenSceneGraphRoot
        -DOSG_BUILD_DIR=$CurrentDir/build/osg_webgpu/osg
        -DANGLE_INCLUDE_DIR=$AngleWasmRoot/include
        -DOPENGL_INCLUDE_DIR=$AngleWasmRoot/include
        -DEGL_INCLUDE_DIR=$AngleWasmRoot/include
        -DOPENGL_gl_LIBRARY=$AngleWasmRoot/lib/libGLESv2_EGL.a
        -DEGL_LIBRARY=$AngleWasmRoot/lib/libGLESv2_EGL.a"
    if [ "$SkipOsgBuild" = 0 ]; then
        cd $CurrentDir/build/osg_webgpu
        if [ "$SkipCMakeConfig" = 0 ]; then
            # ThirdDepOptions also lets OSG build its png/jpeg plugins, which the
            # textures embedded in Sponza.osgb need at read time
            $CMakeExe $ThirdDepOptions $ExtraOptions $CurrentDir/helpers/osg_builder/webgpu
        fi
        cmake --build . -j8 --target install --config Release || exit 1
    fi

    if [ ! -f "$CurrentDir/build/sdk_wasm_webgpu/lib/libosgViewer.a" ]; then
        echo "libosgViewer.a was not installed in build/sdk_wasm_webgpu/lib"
        exit 1
    fi

elif [ "$BuildMode" = '8' ]; then

    # IOS toolchain (cross-compiled GLES 3 static libraries)
    if [ ! -d "$CurrentDir/build/osg_ios" ]; then
        mkdir $CurrentDir/build/osg_ios
    fi

    ExtraOptions="
        -DCMAKE_SYSTEM_NAME=iOS
        -DCMAKE_OSX_SYSROOT=$IosSdkPath
        -DCMAKE_OSX_ARCHITECTURES=arm64
        -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0
        -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk_ios
        -DOPENGL_PROFILE=GLES3
        -DOSG_BUILD_PLATFORM_IPHONE=ON
        -DOSG_WINDOWING_SYSTEM=IOS
        -DIPHONE_SDKVER=$IosSdkVersion
        -DDYNAMIC_OPENSCENEGRAPH=OFF
        -DDYNAMIC_OPENTHREADS=OFF
        -DBUILD_OSG_APPLICATIONS=OFF
        -DBUILD_OSG_EXAMPLES=OFF"
    if [ "$SkipOsgBuild" = 0 ]; then
        cd $CurrentDir/build/osg_ios
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe $ThirdDepOptions $ExtraOptions $OpenSceneGraphRoot
        fi
        cmake --build . -j8 --target install --config Release || exit 1
    fi

else

    # OpenGL default
    if [ ! -d "$CurrentDir/build/osg_def" ]; then
        mkdir $CurrentDir/build/osg_def
    fi

    ExtraOptions="
        -DCMAKE_INSTALL_RPATH=$CurrentDir/build/sdk/lib
        -DCMAKE_INSTALL_PREFIX=$CurrentDir/build/sdk"
    if [ "$PlatformMac" = 1 ]; then
        # OSG defaults the macOS deployment target to 10.9 / x86_64, which the
        # arm64 toolchain of Apple Silicon does not accept
        ExtraOptions="$ExtraOptions
        -DCMAKE_OSX_ARCHITECTURES=$MacOsxArch
        -DCMAKE_OSX_DEPLOYMENT_TARGET=$MacOsxDeploymentTarget"
    fi
    if [ "$SkipOsgBuild" = 0 ]; then
        cd $CurrentDir/build/osg_def
        if [ "$SkipCMakeConfig" = 0 ]; then
            $CMakeExe $ThirdDepOptions $ExtraOptions $OpenSceneGraphRoot
        fi
        cmake --build . -j8 --target install --config Release || exit 1
    fi

fi

# Build osgEarth (Optional)
WithOsgEarth=0
if [ "$BuildMode" = '4' ]; then

    if [ -d "$CurrentDir/../osgearth-wasm" ]; then

        # WASM toolchain (WebGL 2)
        if [ ! -d "$CurrentDir/build/osgearth_wasm2" ]; then
            mkdir $CurrentDir/build/osgearth_wasm2
        fi

        echo "*** Building osgEarth 2.10..."
        ExtraOptions2="
            -DOSG_DIR=$CurrentDir/build/sdk_wasm2
            -DTHIRDPARTY_ROOT=$CurrentDir/../Dependencies/wasm
            -DUSE_WASM_OPTIONS=$UseWasmOption
            -DOSGEARTH_SOURCE_DIR=$CurrentDir/../osgearth-wasm
            -DOSGEARTH_BUILD_DIR=$CurrentDir/build/osgearth_wasm2/osgearth"
        cd $CurrentDir/build/osgearth_wasm2
        $CMakeExe $ExtraOptions $ExtraOptions2 $CurrentDir/helpers/osg_builder/wasm2_oe
        make install || exit 1
        WithOsgEarth=1

    else
        echo "osgEarth-WASM not found. Please download it and unzip in ../osgearth-wasm if you wish."
    fi

fi

# Build osgVerse
echo "*** Building osgVerse..."
if [ "$BuildMode" = '3' ]; then

    # WASM toolchain (WebGL 1)
    if [ ! -d "$CurrentDir/build/verse_wasm" ]; then
        mkdir $CurrentDir/build/verse_wasm
    fi

    OsgRootLocation="$CurrentDir/build/sdk_wasm"
    cd $CurrentDir/build/verse_wasm
    $CMakeExe -DUSE_WASM_OPTIONS=$UseWasmOption -DOSG_ROOT="$OsgRootLocation" $ThirdDepOptions $ExtraOptions $CurrentDir
    cmake --build . -j8 --target install --config Release || exit 1

elif [ "$BuildMode" = '4' ]; then

    # WASM toolchain (WebGL 2)
    if [ ! -d "$CurrentDir/build/verse_wasm2" ]; then
        mkdir $CurrentDir/build/verse_wasm2
    fi

    OsgRootLocation="$CurrentDir/build/sdk_wasm2"
    cd $CurrentDir/build/verse_wasm2
    $CMakeExe -DUSE_WASM_OPTIONS=$UseWasmOption -DUSE_WASM_OSGEARTH=$WithOsgEarth -DOSG_ROOT="$OsgRootLocation" $ThirdDepOptions $ExtraOptions $CurrentDir
    cmake --build . -j8 --target install --config Release || exit 1

elif [ "$BuildMode" = '5' ]; then

    # Android toolchain
    cd $CurrentDir/android
    ./gradlew assemble${AndroidBuildType} -Pabi=$AndroidAbi || exit 1
    # adb install -r android/app/build/outputs/apk/debug/app-debug.apk
    # adb logcat -s osgVerse SDL

elif [ "$BuildMode" = '6' ]; then

    # HarmonyOS toolchain: OpenGL ES
    if [ ! -d "$CurrentDir/build/verse_harmony${HarmonySuffix}" ]; then
        mkdir -p "$CurrentDir/build/verse_harmony${HarmonySuffix}"
    fi
    cd "$CurrentDir/build/verse_harmony${HarmonySuffix}" || exit 1

    ExtraOptions2="
        -DOPENGL_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/opengl
        -DOSG_EGL_LIBRARY=$EGL_LibPath -DOSG_GLES_LIBRARY=$GLES_LibPath
        -DVERSE_ENABLE_GLFW=OFF"
    OsgRootLocation="$CurrentDir/build/sdk_harmony${HarmonySuffix}"
    $CMakeExe $ThirdDepOptions $ExtraOptions $ExtraOptions2 \
        -DOSG_ROOT="$OsgRootLocation" "$CurrentDir" || exit 1
    cmake --build . -j8 --target install --config Release || exit 1

elif [ "$BuildMode" = '7' ]; then

    # WASM toolchain (WebGPU, with GLES 3 served by gles-on-webgpu)
    if [ ! -d "$CurrentDir/build/verse_wasm_webgpu" ]; then
        mkdir $CurrentDir/build/verse_wasm_webgpu
    fi

    # Only the libraries are built: the wasm demos shipped with osgVerse target
    # WebGL 2 (SDL window + -sFULL_ES3), which this build does not use. The
    # WebGPU counterparts are wasm/wgpu_*_demo, built below.
    OsgRootLocation="$CurrentDir/build/sdk_wasm_webgpu"
    cd $CurrentDir/build/verse_wasm_webgpu
    $CMakeExe -DUSE_WASM_OPTIONS=$UseWasmOption -DVERSE_USE_WEBGPU=ON \
        -DVERSE_BUILD_EXAMPLES=OFF -DVERSE_ENABLE_GLFW=OFF -DVERSE_BUILD_WITH_CUDA=OFF \
        -DOSG_GLES_INCLUDE_DIR=$AngleWasmRoot/include \
        -DOSG_GLES_LIBRARY=$AngleWasmRoot/lib/libGLESv2_EGL.a \
        -DOSG_EGL_LIBRARY=$AngleWasmRoot/lib/libGLESv2_EGL.a \
        -DCMAKE_C_FLAGS="-I$AngleWasmRoot/include" \
        -DCMAKE_CXX_FLAGS="-I$AngleWasmRoot/include" \
        -DOSG_ROOT="$OsgRootLocation" $ThirdDepOptions $ExtraOptions $CurrentDir
    cmake --build . -j8 --config Release --target $VerseLibraryTargets \
        osgdb_verse_ktx osgdb_verse_tiles osgdb_verse_ogc osgdb_verse_web osgdb_verse_3dgs || exit 1

    if [ ! -f "$CurrentDir/build/verse_wasm_webgpu/lib/libosgVersePipeline.a" ]; then
        echo "osgVerse libraries were not produced in build/verse_wasm_webgpu/lib"
        exit 1
    fi

    # The WebGPU demos are configured as their own projects because a WebGPU build
    # links different libraries than the WebGL 2 build above.
    for DemoName in wgpu_simple_demo wgpu_earth_demo wgpu_gaussian_demo; do
        DemoBuildDir="$CurrentDir/build/${DemoName%_demo}_wasm"
        echo "*** Building wasm/$DemoName..."
        if [ ! -d "$DemoBuildDir" ]; then
            mkdir -p "$DemoBuildDir"
        fi
        cd "$DemoBuildDir"
        $CMakeExe -DCMAKE_TOOLCHAIN_FILE="$EmsdkToolchain" \
            -DANGLE_WASM_ROOT=$AngleWasmRoot \
            -DOSG_SDK=$CurrentDir/build/sdk_wasm_webgpu \
            -DVERSE_BUILD=$CurrentDir/build/verse_wasm_webgpu \
            -DOSGVERSE_SRC=$CurrentDir \
            -DTHIRDPARTY_WASM=$ThirdPartyBuildDir \
            "$CurrentDir/wasm/$DemoName" || exit 1
        cmake --build . -j8 || exit 1
    done

    echo "The pages are ready. Serve one output folder with a COOP/COEP server for SharedArrayBuffer:"
    echo "  build/wgpu_simple_wasm/out   -> osgVerse_WebGPUSimple.html"
    echo "  build/wgpu_earth_wasm/out    -> osgVerse_WebGPUEarth.html"
    echo "  build/wgpu_gaussian_wasm/out -> osgVerse_WebGPUGaussian.html"
    echo "  cd <that folder> && python3 $CurrentDir/wasm/run_webserver.py"

elif [ "$BuildMode" = '8' ]; then

    # IOS toolchain (experimental): only the osgVerse static libraries are built,
    # against the OSG static SDK in build/sdk_ios produced in the section above
    if [ ! -d "$CurrentDir/build/verse_ios" ]; then
        mkdir $CurrentDir/build/verse_ios
    fi

    OsgRootLocation="$CurrentDir/build/sdk_ios"
    cd $CurrentDir/build/verse_ios
    # OPENGL_INCLUDE_DIR must be set explicitly for iOS: there is no libGL to
    # find, and the OSG iOS build leaves the variable at NOTFOUND, which CMake
    # then rejects in every module that propagates the include directories.
    # The GLES headers themselves (<OpenGLES/ES3/gl.h>) resolve through the
    # iPhoneOS SDK framework search path that clang adds for the sysroot.
    $CMakeExe -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$IosSdkPath" \
        -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
        -DOPENGL_INCLUDE_DIR="$IosSdkPath/System/Library/Frameworks" \
        -DOPENGL_gl_LIBRARY="$IosSdkPath/System/Library/Frameworks/OpenGLES.framework" \
        -DVERSE_BUILD_EXAMPLES=OFF -DVERSE_BUILD_WITH_QT=OFF -DVERSE_BUILD_WITH_CUDA=OFF \
        -DVERSE_ENABLE_GLFW=OFF \
        -DVERSE_STATIC_BUILD=ON -DVERSE_USE_OSG_STATIC=ON \
        -DOSG_ROOT="$OsgRootLocation" $ThirdDepOptions $ExtraOptions $CurrentDir || exit 1
    cmake --build . -j8 --config Release --target $VerseLibraryTargets || exit 1

else

    # Default toolchain
    if [ "$BuildMode" = '1' ]; then
        ExtraOptions2="-DOPENGL_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/opengl"
        OsgRootLocation="$CurrentDir/build/sdk_core"
        if [ ! -d "$CurrentDir/build/verse_core" ]; then
            mkdir $CurrentDir/build/verse_core
        fi
        cd $CurrentDir/build/verse_core
    elif [ "$BuildMode" = '2' ]; then
        if [ "$PlatformMac" = 1 ]; then
            ExtraOptions2="
                -DCMAKE_BUILD_RPATH=$CurrentDir/build/sdk_es/lib
                -DVERSE_BUILD_WITH_ANGLE=ON
                -DOSG_EGL_INCLUDE_DIR=$AngleRoot/include
                -DOSG_GLES_INCLUDE_DIR=$AngleRoot/include
                -DOSG_EGL_LIBRARY=$CurrentDir/build/sdk_es/lib/libEGL.dylib
                -DOSG_GLES_LIBRARY=$CurrentDir/build/sdk_es/lib/libGLESv2.dylib
                -DSDL2_INCLUDE_DIR=$SDL2_IncludeDir
                -DSDL2_LIB_DIR=$SDL2_LibDir"
        else
            ExtraOptions2="-DOPENGL_INCLUDE_DIR=$CurrentDir/helpers/toolchain_builder/opengl
                           -DOSG_EGL_LIBRARY=$EGL_LibPath -DOSG_GLES_LIBRARY=$GLES_LibPath"
        fi
        OsgRootLocation="$CurrentDir/build/sdk_es"
        if [ ! -d "$CurrentDir/build/verse_es" ]; then
            mkdir $CurrentDir/build/verse_es
        fi
        cd $CurrentDir/build/verse_es
    else
        ExtraOptions2=""
        OsgRootLocation="$CurrentDir/build/sdk"
        if [ ! -d "$CurrentDir/build/verse_def" ]; then
            mkdir $CurrentDir/build/verse_def
        fi
        cd $CurrentDir/build/verse_def
    fi
    $CMakeExe -DOSG_ROOT="$OsgRootLocation" $ThirdDepOptions $ExtraOptions $ExtraOptions2 $CurrentDir
    cmake --build . -j8 --target install --config Release || exit 1

fi

# Reset some OpenSceneGraph source code
if [ "$SkipOsgBuild" = 0 ]; then
    echo "*** Automatically unpatching source code..."
    PatchFileSafely 's/ADD_PLUGIN_DIRECTORY(#cfg)/#ADD_PLUGIN_DIRECTORY(cfg)/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    PatchFileSafely 's/ADD_PLUGIN_DIRECTORY(#obj)/#ADD_PLUGIN_DIRECTORY(obj)/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    PatchFileSafely 's/ADD_PLUGIN_DIRECTORY(#ffmpeg)/#ADD_PLUGIN_DIRECTORY(ffmpeg)/g' "$OpenSceneGraphRoot/src/osgPlugins/CMakeLists.txt"
    PatchFileSafely 's/#ANDROID_3RD_PARTY(#)/ANDROID_3RD_PARTY()/g' "$OpenSceneGraphRoot/CMakeLists.txt"
    PatchFileSafely 's#NULL;\/\/dlopen\/\/(#dlopen(#g' "$OpenSceneGraphRoot/src/osgDB/DynamicLibrary.cpp"
    PatchFileSafely 's#;\/\/glTexParameterf(target, \/\/GL_TEXTURE_LOD_BIAS, _lodbias)#glTexParameterf(target, GL_TEXTURE_LOD_BIAS, _lodbias)#g' "$OpenSceneGraphRoot/src/osg/Texture.cpp"
    PatchFileSafely 's#isTexture2DArraySupported = isTexture3DSupported;\/\/validContext#isTexture2DArraySupported = validContext#g' "$OpenSceneGraphRoot/src/osg/GLExtensions.cpp"
    if [ "$BuildMode" = '6' ]; then
        PatchFileSafely 's/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_TESTCANCEL)/ADD_DEFINITIONS(-DHAVE_PTHREAD_TESTCANCEL)/g' "$OpenSceneGraphRoot/src/OpenThreads/pthreads/CMakeLists.txt"
        PatchFileSafely 's/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_CANCEL)/ADD_DEFINITIONS(-DHAVE_PTHREAD_CANCEL)/g' "$OpenSceneGraphRoot/src/OpenThreads/pthreads/CMakeLists.txt"
        PatchFileSafely 's/#ADD_DEFINITIONS(#-DHAVE_PTHREAD_SETCANCELSTATE)/ADD_DEFINITIONS(-DHAVE_PTHREAD_SETCANCELSTATE)/g' "$OpenSceneGraphRoot/src/OpenThreads/pthreads/CMakeLists.txt"
    fi
    if [ "$PlatformMac" = 1 ] && [ "$BuildMode" = '2' ]; then
        PatchFileSafely 's/^\([[:space:]]*\)#UNSET(OPENGL_gl_LIBRARY CACHE)/\1UNSET(OPENGL_gl_LIBRARY CACHE)/g' "$OpenSceneGraphRoot/CMakeLists.txt"
        PatchFileSafely 's/^\([[:space:]]*\)#UNSET(OPENGL_INCLUDE_DIR CACHE)/\1UNSET(OPENGL_INCLUDE_DIR CACHE)/g' "$OpenSceneGraphRoot/CMakeLists.txt"
    fi
fi
if [ "$BuildMode" = '6' ]; then
    PatchFileSafely '0,/#if defined(__APPLE__) || defined(__OHOS__)/s//#if defined(__APPLE__)/' "$CurrentDir/helpers/bim_reader/src/core/DoubleConvert.h"
fi

# Remind how to launch the macOS GLES viewer (GoogleAngle to Metal)
if [ "$PlatformMac" = 1 ] && [ "$BuildMode" = '2' ]; then
    echo "To run the macOS GLES 3 viewer:"
    echo "  cd $CurrentDir/build/sdk_es/bin && ./osgVerse_Viewer_SDL"
fi
