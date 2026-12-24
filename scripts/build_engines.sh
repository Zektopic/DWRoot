#!/usr/bin/env bash
# Build all DWRoot native engines (aarch64) and install them into
# app/src/main/jniLibs/arm64-v8a/ as lib*.so so Android packages them as
# executable files in the app's native library directory.
#
# Requires: Android NDK r29+ (aarch64-linux-android29-clang), JDK 17+,
#           Android build-tools (d8), platform android.jar, xxd.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-$HOME/android-sdk/ndk/29.0.14206865}}"
TOOLBIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
CC="$TOOLBIN/aarch64-linux-android29-clang"
STRIP="$TOOLBIN/llvm-strip"
[ -x "$CC" ] || { echo "error: NDK clang not found at $CC" >&2; exit 1; }

OUT="$ROOT/app/src/main/jniLibs/arm64-v8a"
mkdir -p "$OUT"
chmod -R u+w "$OUT" 2>/dev/null || true

echo "== [1/4] DirtyFrag engine (engines/df, GPL-2.0, from DFRoot) =="
cd "$ROOT/engines/df"
$CC -O2 -nostdlib -static -ffreestanding -fno-stack-protector \
    -o splicehelper splicehelper.c
$STRIP splicehelper || true
$CC -O2 -fno-stack-protector -fomit-frame-pointer -I. \
    exp.c libcxx.S libcxx_nokia.S elf_parser.c -o "$OUT/libdfengine.so" -llog \
    -Wl,-z,max-page-size=16384
$CC -O2 -static -fno-stack-protector -fomit-frame-pointer \
    bootstrap.c -o "$OUT/libbootstrap.so" -Wl,-z,max-page-size=16384
$CC -O2 -Wall -o "$OUT/librshd.so" nokia/rshd.c -Wl,-z,max-page-size=16384
$CC -O2 -Wall -o "$OUT/librsh.so" nokia/rsh.c -Wl,-z,max-page-size=16384
$STRIP "$OUT/librshd.so" "$OUT/librsh.so" || true
ls -l "$OUT/libdfengine.so" "$OUT/libbootstrap.so" "$OUT/librshd.so" "$OUT/librsh.so"

echo "== [2/4] DirtyWrap engine (engines/dw, GPL-2.0, from DirtyWrap-Android) =="
cd "$ROOT/engines/dw"
NDK="$NDK" ALLOW_PREBUILT_KO=1 bash build/build.sh
cp files/dw_netd_root_full "$OUT/libdwengine.so"
ls -l "$OUT/libdwengine.so"

echo "== [3/4] DirtyClone engine (engines/dc, GPL-3.0, from dirtyclone-cli) =="
cd "$ROOT/engines/dc"
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/android-sdk}}"
: "${ANDROID_JAR:=$SDK/platforms/android-35/android.jar}"
if [ ! -f "$ANDROID_JAR" ]; then
  # fall back to any installed platform
  ANDROID_JAR="$(ls "$SDK"/platforms/android-*/android.jar 2>/dev/null | sort -V | tail -1 || true)"
fi
[ -f "$ANDROID_JAR" ] || { echo "error: android.jar not found (set ANDROID_JAR)" >&2; exit 1; }
D8="${D8:-$(ls "$SDK"/build-tools/*/d8 2>/dev/null | sort -V | tail -1 || true)}"
[ -x "$D8" ] || { echo "error: d8 not found (set D8)" >&2; exit 1; }
export ANDROID_NDK_HOME="$NDK" ANDROID_JAR D8
export JAVA_HOME="${JAVA_HOME:-$HOME/jdk}"
export PATH="$JAVA_HOME/bin:$(dirname "$D8"):$PATH"
bash build.sh
cp out/dc "$OUT/libdcengine.so"
ls -l "$OUT/libdcengine.so"

echo "== [4/4] GhostLock engine (engines/gl, GPL-3.0, LSPrivilege native) =="
cd "$ROOT"
if [ ! -f engines/gl/lsprivilege ]; then
  echo "error: engines/gl/lsprivilege missing; run scripts/fetch_gl.sh first" >&2
  exit 1
fi
cp engines/gl/lsprivilege "$OUT/libglengine.so"
mkdir -p app/src/main/assets/glprofiles
cp engines/gl/profiles/*.bin app/src/main/assets/glprofiles/ 2>/dev/null || true
ls -l "$OUT/libglengine.so"

echo "== done =="
ls -lh "$OUT"
