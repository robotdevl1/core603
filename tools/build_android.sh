#!/bin/bash
# The Android board build (phase 1 of docs/ANDROID.md; TECHNICAL 17):
#   tools/build_android.sh        build-android/cab603_headless for ARM64 phones
#   tools/build_android.sh --app  the app (phase 3): build-android-app/cab603.apk, no game data
#   tools/build_android.sh --app --release  the same, a release build signed with our key:
#       CAB603_KEYSTORE (file; default ~/.config/cab603/cab603-release.p12), the password in
#       CAB603_KEYSTORE_PASS or else the file beside it, cab603-release.pass (one line, chmod 600),
#       CAB603_KEY_ALIAS (default cab603);
#       CAB603_VERSION_NAME / CAB603_VERSION_CODE set the app's version (CI: from the tag)
# Only the headless program (no SDL, no app yet): it is run from `adb shell`
# in /data/local/tmp/cab603/. Needs the Android NDK (version below) under
# $ANDROID_HOME (default ~/Android/Sdk), cmake, ninja, glslc and a C
# compiler for this machine.
set -e
# the program's version (tools/version.cmake), the same as the app's when given
export CAB603_VERSION="${CAB603_VERSION:-${CAB603_VERSION_NAME:-}}"
cd "$(dirname "$0")/.."
NDK_VERSION=30.0.16248370
API=31   # Android 12; the Vulkan 1.3 calls are looked up at run time (TECHNICAL 17)
SDK=${ANDROID_HOME:-$HOME/Android/Sdk}
# the pinned NDK when installed: a runner's ANDROID_NDK_HOME may be an older one
# (GitHub's 27.3 defines a PAGE_MASK macro that breaks src/core/cpu/ppc.h)
NDK=$SDK/ndk/$NDK_VERSION
[ -d "$NDK" ] || NDK=${ANDROID_NDK_HOME:-$NDK}
[ -f "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "NDK $NDK_VERSION not found at $NDK (TECHNICAL 17)."; exit 1; }
if [ "$1" = "--app" ]; then
    # libmain.so (cab603 with SDL static inside) by our CMake, then the APK by Gradle (android/, the core's template, filled by src/games/android/):
    # SDL's own Java and Gradle wrapper, taken from the fetched SDL source so they match it
    BUILD=build-android-app
    # what Gradle and the signing need, checked before the long native build
    KIND=debug TASK=assembleDebug
    if [ "$2" = "--release" ]; then
        KIND=release TASK=assembleRelease
        KEYDIR=${XDG_CONFIG_HOME:-$HOME/.config}/cab603
        CAB603_KEYSTORE=${CAB603_KEYSTORE:-$KEYDIR/cab603-release.p12}
        if [ -n "${CAB603_KEYSTORE_PASS:-}" ]; then KSPASS=env:CAB603_KEYSTORE_PASS
        elif [ -f "$KEYDIR/cab603-release.pass" ]; then KSPASS=file:$KEYDIR/cab603-release.pass
        else KSPASS=; fi
        [ -f "$CAB603_KEYSTORE" ] && [ -n "$KSPASS" ] || {
            echo "--release needs the key ($CAB603_KEYSTORE) and its password: CAB603_KEYSTORE_PASS or $KEYDIR/cab603-release.pass (TECHNICAL 17)."; exit 1; }
    fi
    JDK=${JAVA17_HOME:-/usr/lib/jvm/java-17-openjdk}
    [ -x "$JDK/bin/java" ] || { echo "JDK 17 not found at $JDK (set JAVA17_HOME; TECHNICAL 17)."; exit 1; }
    cmake -S . -B $BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-$API -DANDROID_STL=c++_static \
        -DD2_FETCH_SDL=ON >/dev/null
    ninja -C $BUILD cab603
    SDL_SRC=$PWD/$BUILD/_deps/sdl3-src
    mkdir -p $BUILD/jniLibs/arm64-v8a
    # stripped (41 MB -> 6 MB); Gradle does not strip it without an NDK of its own
    "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded \
        -o $BUILD/jniLibs/arm64-v8a/libmain.so $BUILD/libmain.so
    # libadrenotools' hooks (a custom GPU driver, TECHNICAL 17 "Custom GPU drivers"): read from the
    # app's native library folder, so the APK keeps its libraries unpacked (useLegacyPackaging)
    for h in hook_impl main_hook; do
        "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded \
            -o $BUILD/jniLibs/arm64-v8a/lib$h.so $(find $BUILD/_deps/adrenotools-build -name "lib$h.so" | head -1)
    done
    rm -rf $BUILD/gradle/app/outputs/apk   # (else Gradle updates the APK in place, keeping holes)
    VERSION=()
    [ -n "${CAB603_VERSION_NAME:-}" ] && VERSION+=(-Pcore603.versionName="$CAB603_VERSION_NAME")
    [ -n "${CAB603_VERSION_CODE:-}" ] && VERSION+=(-Pcore603.versionCode="$CAB603_VERSION_CODE")
    JAVA_HOME=$JDK ANDROID_HOME=$SDK "$SDL_SRC/android-project/gradlew" -q -p android \
        -Pcore603.jniLibs="$PWD/$BUILD/jniLibs" -Pcore603.sdlJava="$SDL_SRC/android-project/app/src/main/java" \
        -Pcore603.buildDir="$PWD/$BUILD/gradle" -Pgame.dir="$PWD/src/games/android" "${VERSION[@]}" $TASK
    if [ $KIND = release ]; then
        # Gradle leaves a release build unsigned (no key in the project): aligned already, signed here
        TOOLS=$(ls -d "$SDK"/build-tools/* | sort -V | tail -1)
        "$TOOLS/apksigner" sign --ks "$CAB603_KEYSTORE" --ks-pass "$KSPASS" \
            --ks-key-alias "${CAB603_KEY_ALIAS:-cab603}" \
            --out $BUILD/cab603.apk $BUILD/gradle/app/outputs/apk/release/app-release-unsigned.apk
        "$TOOLS/apksigner" verify $BUILD/cab603.apk
    else
        cp $BUILD/gradle/app/outputs/apk/debug/app-debug.apk $BUILD/cab603.apk
    fi
    echo "$BUILD/cab603.apk"
    exit 0
fi
BUILD=build-android
cmake -S . -B $BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-$API \
    -DD2_HEADLESS_ONLY=ON >/dev/null
ninja -C $BUILD cab603_headless
