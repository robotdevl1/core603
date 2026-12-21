#!/bin/bash
# A game's Android builds (Cab603's docs/ANDROID.md; TECHNICAL 17). Run from the
# game's folder; its core603.conf names the programs (PROGRAM, HEADLESS), the
# app's part (ANDROID_DIR: Gradle's -Pgame.dir), the environment's prefix
# (ENV_PREFIX, below P) and the key's name (KEY_NAME, below K):
#   core/tools/build_android.sh        build-android/<HEADLESS> for ARM64 phones
#   core/tools/build_android.sh --app  the app: build-android-app/<PROGRAM>.apk, no game data
#   core/tools/build_android.sh --app --release  the same, a release build signed with the game's key:
#       P_KEYSTORE (file; default ~/.config/K/K-release.p12), the password in
#       P_KEYSTORE_PASS or else the file beside it, K-release.pass (one line, chmod 600),
#       P_KEY_ALIAS (default K);
#       P_VERSION_NAME / P_VERSION_CODE set the app's version (CI: from the tag)
# The headless program (no SDL, no app) is run from `adb shell` in
# /data/local/tmp/<PROGRAM>/. Needs the Android NDK (version below) under
# $ANDROID_HOME (default ~/Android/Sdk), cmake, ninja, glslc and a C
# compiler for this machine.
set -e
. "$(dirname "$0")/game_conf.sh"
: "${PROGRAM:?core603.conf has no PROGRAM}" "${ENV_PREFIX:?core603.conf has no ENV_PREFIX}"
K=${KEY_NAME:-$PROGRAM}
VERSION_NAME=$(game_env VERSION_NAME); VERSION_CODE=$(game_env VERSION_CODE)
# the program's version (core/tools/version.cmake reads P_VERSION), the same as the app's when given
v=${ENV_PREFIX}_VERSION; export "$v=${!v:-$VERSION_NAME}"
NDK_VERSION=30.0.16248370
API=31   # Android 12; the Vulkan 1.3 calls are looked up at run time (TECHNICAL 17)
SDK=${ANDROID_HOME:-$HOME/Android/Sdk}
# the pinned NDK when installed: a runner's ANDROID_NDK_HOME may be an older one
# (GitHub's 27.3 defines a PAGE_MASK macro that breaks core603's src/core/cpu/ppc.h)
NDK=$SDK/ndk/$NDK_VERSION
[ -d "$NDK" ] || NDK=${ANDROID_NDK_HOME:-$NDK}
[ -f "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "NDK $NDK_VERSION not found at $NDK (TECHNICAL 17)."; exit 1; }
if [ "$1" = "--app" ]; then
    # libmain.so (the game's program with SDL static inside) by its CMake, then the APK by Gradle
    # (core603's android/, the template, filled by the game's ANDROID_DIR):
    # SDL's own Java and Gradle wrapper, taken from the fetched SDL source so they match it
    BUILD=build-android-app
    # what Gradle and the signing need, checked before the long native build
    KIND=debug TASK=assembleDebug
    if [ "$2" = "--release" ]; then
        KIND=release TASK=assembleRelease
        KEYDIR=${XDG_CONFIG_HOME:-$HOME/.config}/$K
        KEYSTORE=$(game_env KEYSTORE); KEYSTORE=${KEYSTORE:-$KEYDIR/$K-release.p12}
        if [ -n "$(game_env KEYSTORE_PASS)" ]; then KSPASS=env:${ENV_PREFIX}_KEYSTORE_PASS
        elif [ -f "$KEYDIR/$K-release.pass" ]; then KSPASS=file:$KEYDIR/$K-release.pass
        else KSPASS=; fi
        [ -f "$KEYSTORE" ] && [ -n "$KSPASS" ] || {
            echo "--release needs the key ($KEYSTORE) and its password: ${ENV_PREFIX}_KEYSTORE_PASS or $KEYDIR/$K-release.pass (TECHNICAL 17)."; exit 1; }
    fi
    JDK=${JAVA17_HOME:-/usr/lib/jvm/java-17-openjdk}
    [ -x "$JDK/bin/java" ] || { echo "JDK 17 not found at $JDK (set JAVA17_HOME; TECHNICAL 17)."; exit 1; }
    cmake -S . -B $BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-$API -DANDROID_STL=c++_static \
        -DD2_FETCH_SDL=ON >/dev/null
    ninja -C $BUILD $PROGRAM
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
    [ -n "$VERSION_NAME" ] && VERSION+=(-Pcore603.versionName="$VERSION_NAME")
    [ -n "$VERSION_CODE" ] && VERSION+=(-Pcore603.versionCode="$VERSION_CODE")
    JAVA_HOME=$JDK ANDROID_HOME=$SDK "$SDL_SRC/android-project/gradlew" -q -p "$CORE603/android" \
        -Pcore603.jniLibs="$PWD/$BUILD/jniLibs" -Pcore603.sdlJava="$SDL_SRC/android-project/app/src/main/java" \
        -Pcore603.buildDir="$PWD/$BUILD/gradle" -Pgame.dir="$PWD/${ANDROID_DIR:?core603.conf has no ANDROID_DIR}" "${VERSION[@]}" $TASK
    if [ $KIND = release ]; then
        # Gradle leaves a release build unsigned (no key in the project): aligned already, signed here
        TOOLS=$(ls -d "$SDK"/build-tools/* | sort -V | tail -1)
        ALIAS=$(game_env KEY_ALIAS)
        "$TOOLS/apksigner" sign --ks "$KEYSTORE" --ks-pass "$KSPASS" \
            --ks-key-alias "${ALIAS:-$K}" \
            --out $BUILD/$PROGRAM.apk $BUILD/gradle/app/outputs/apk/release/app-release-unsigned.apk
        "$TOOLS/apksigner" verify $BUILD/$PROGRAM.apk
    else
        cp $BUILD/gradle/app/outputs/apk/debug/app-debug.apk $BUILD/$PROGRAM.apk
    fi
    echo "$BUILD/$PROGRAM.apk"
    exit 0
fi
BUILD=build-android
cmake -S . -B $BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-$API \
    -DD2_HEADLESS_ONLY=ON >/dev/null
ninja -C $BUILD ${HEADLESS:?core603.conf has no HEADLESS}
