#!/usr/bin/env bash
# bash tools/build_linux.sh: fetches the build tools once (about 800 MB, 3 GB unpacked), runs the tests that need no device and builds the app.
# Needs curl, unzip, g++, JDK 17 and Python 3 with numpy and Pillow. Fetching the Android SDK and NDK means accepting their terms:
# https://developer.android.com/studio/terms
# The app is signed with a throwaway key made in out/: it cannot update an installed release, and must not be released.
set -euo pipefail
cd "$(dirname "$0")/.."
T=${FG_TOOLS:-$HOME/.cache/fg-tools}
mkdir -p "$T" out
for c in curl unzip g++ java javac keytool python3; do command -v $c >/dev/null || { echo "missing: $c"; exit 1; }; done
python3 -c 'import numpy, PIL' || { echo "missing: pip install numpy Pillow"; exit 1; }

get() {  # url, sum program, sum, folder inside the archive ('' for all of it), target
    [ -e "$T/$5" ] && return
    local w
    w=$(mktemp -d "$T/get.XXXX")
    curl -fL --retry 3 -sS -o "$w/a.zip" "$1"
    echo "$3  $w/a.zip" | "$2" -c --quiet
    unzip -q "$w/a.zip" -d "$w/x"
    mkdir -p "$(dirname "$T/$5")"
    mv "$w/x${4:+/$4}" "$T/$5"  # last, so an interrupted run starts over
    rm -rf "$w"
}
G=https://dl.google.com/android/repository
get $G/platform-35_r02.zip sha1sum 0bb560a90a7a2cbd0dd8348224d518b638fe7949 android-35 sdk/platforms/android-35
get $G/build-tools_r35_linux.zip sha1sum 2cfaa0bbb2336e9ec18ed3ecea84fa2e2af607bc android-15 sdk/build-tools/35.0.0
get $G/android-ndk-r27c-linux.zip sha1sum 090e8083a715fdb1a3e402d0763c388abb03fb4e android-ndk-r27c ndk
get https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-linux-x86_64-release.zip \
    sha256sum ee144a7353953a92ab4f80847d352697fb5124b0b103a912ea6b005083f7d1ef '' glslang

bash tools/test.sh
# Compile the diagnostic probe against the same pinned Android SDK, without a device.
ANDROID_HOME="$T/sdk" FRAME_PROBE_BUILD=1 python3 tools/frame_probe_test.py
python3 motion/android/build.py "$T/ndk" "$T/glslang/bin/glslang" out/motion
python3 app/build.py "$T/sdk" "$T/ndk" "$T/glslang/bin/glslang" out/motion/spv out/app out/throwaway.jks out/throwaway.txt
echo "built out/app/fgcontrol.apk"
mkdir -p out/engine
python3 app/pack.py "$T/sdk" out/app out/throwaway.jks out/throwaway.txt custom out/engine/frame-interpolation.dll glslang="$T/glslang/bin/glslang" "ko=직접 빌드한 엔진" "en=Built from the source"
echo "built out/engine/frame-interpolation.dll: docs/CUSTOM_ENGINE.md says how to use it with the released app"
