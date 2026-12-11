#!/bin/bash
# The Android board build (phase 1 of docs/ANDROID.md; TECHNICAL 17):
#   tools/build_android.sh     build-android/cab603_headless for ARM64 phones
# Only the headless program (no SDL, no app yet): it is run from `adb shell`
# in /data/local/tmp/cab603/. Needs the Android NDK (version below) under
# $ANDROID_HOME (default ~/Android/Sdk), cmake, ninja, glslc and a C
# compiler for this machine.
set -e
cd "$(dirname "$0")/.."
NDK_VERSION=30.0.16248370
API=31   # Android 12; the Vulkan 1.3 calls are looked up at run time (TECHNICAL 17)
SDK=${ANDROID_HOME:-$HOME/Android/Sdk}
NDK=${ANDROID_NDK_HOME:-$SDK/ndk/$NDK_VERSION}
[ -f "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "NDK $NDK_VERSION not found at $NDK (TECHNICAL 17)."; exit 1; }
BUILD=build-android
cmake -S . -B $BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-$API \
    -DD2_HEADLESS_ONLY=ON >/dev/null
ninja -C $BUILD cab603_headless
