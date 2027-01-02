#!/bin/sh
# Run from the repository root with Android SDK 35, NDK clang and Vulkan SDK.
set -eu
: "${OUT:?set an empty build directory}" "${CLANG:?}" "${ANDROID_JAR:?}"
src=tools/upscale
mkdir -p "$OUT/classes" "$OUT/dex"
javac -encoding UTF-8 -source 17 -target 17 -cp "$ANDROID_JAR" -d "$OUT/classes" \
  live/Live.java live/java/ServerJars.java "$src/Scene.java" "$src/Direct.java"
jar cf "$OUT/scene.jar" -C "$OUT/classes" .
d8 --lib "$ANDROID_JAR" --min-api 33 --output "$OUT/dex" "$OUT/scene.jar"
cp "$OUT/dex/classes.dex" "$OUT/live.dex"
build() {
    name=$1
    shift
    "$CLANG" --target=aarch64-linux-android33 -O3 -Wall -Wextra -Werror -DSR_VK -DSCENE_AA \
        "$@" -landroid -lvulkan -ldl -lm -o "$OUT/$name"
}
build direct.so -DDIRECT_AHB -shared -fPIC "$src/direct.c"
build direct_replay -DDIRECT_AHB "$src/direct_replay.c"
build aa "$src/sr4.c"
build aa.so -shared -fPIC "$src/scene_display.c"
shader() {
    name=$1
    shift
    glslang -V "$@" "$src/aa.comp" -o "$OUT/$name.spv"
    spirv-val "$OUT/$name.spv"
}
shader prepare -Dprepare
shader restore
shader direct_in -DDIRECT_AHB -Dprepare
shader direct_out -DDIRECT_AHB
cp "$src/game.bin" "$OUT/game.bin"
# The staged JNI baseline reads aa.bin, so both paths get identical weights.
cp "$src/game.bin" "$OUT/aa.bin"
cp "$src/aa.bin" "$OUT/old.bin"
cp "$src/sample.sh" "$OUT/sample.sh"
