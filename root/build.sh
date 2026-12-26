#!/usr/bin/env bash
# Builds the front end with the NDK. usage: NDK_BIN=<ndk>/toolchains/llvm/prebuilt/<host>/bin bash root/build.sh <out dir>
# libfgtap.so must need only libraries SurfaceFlinger already has (no libc++_shared.so): the last lines check that.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; out="${1:?out dir}"; bin="${NDK_BIN:?set NDK_BIN}"
ext=""; [ -f "$bin/clang++.exe" ] && ext=".exe"
cxx="$bin/clang++$ext --target=aarch64-linux-android33 -std=c++20 -O2 -Wall -Wextra -static-libstdc++"
mkdir -p "$out"
$cxx -shared -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -Wl,--exclude-libs,ALL -Wl,-z,defs -Wl,-z,max-page-size=16384 -o "$out/libfgtap.so" "$here/compose/tap.cpp" -llog -ldl -lnativewindow
"$bin/clang$ext" --target=aarch64-linux-android33 -O2 -Wall -Wextra -o "$out/sfwrap" "$here/launch/sfwrap.c"
$cxx -o "$out/fgrecv" "$here/compose/recv.cpp" -lnativewindow
$cxx -o "$out/layout_test" "$here/compose/layout_test.cpp" -lnativewindow
"$bin/llvm-strip$ext" "$out/libfgtap.so" "$out/fgrecv"
"$bin/llvm-readelf$ext" -d "$out/libfgtap.so" | sed -n 's/.*NEEDED.*\[\(.*\)\].*/\1/p' | tee "$out/needed.txt"
! grep -qvE '^(liblog|libdl|libnativewindow|libc|libm)\.so' "$out/needed.txt" || { echo "unexpected library"; exit 1; }
