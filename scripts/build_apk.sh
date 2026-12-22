#!/usr/bin/env bash
# Build DWRoot APK without Gradle using Android build-tools (aapt2, d8,
# zipalign, apksigner) and javac. Useful on build boxes where only the SDK
# command-line tools are installed.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/android-sdk}}"
BT="${BUILD_TOOLS:-$SDK/build-tools/37.0.0}"
PLATFORM_JAR="${ANDROID_JAR:-$SDK/platforms/android-37.0/android.jar}"
JAVA_HOME="${JAVA_HOME:-$HOME/jdk}"
export PATH="$JAVA_HOME/bin:$PATH"

AAPT2="$BT/aapt2"
D8="$BT/d8"
ZIPALIGN="$BT/zipalign"
APKSIGNER="$BT/apksigner"
[ -x "$AAPT2" ] || { echo "error: aapt2 not found at $AAPT2" >&2; exit 1; }
[ -f "$PLATFORM_JAR" ] || { echo "error: android.jar not found at $PLATFORM_JAR" >&2; exit 1; }

B="$ROOT/build/manual"
rm -rf "$B"; mkdir -p "$B/gen" "$B/classes" "$B/dex"

echo "== aapt2 compile/link =="
"$AAPT2" compile --dir app/src/main/res -o "$B/res.zip"
"$AAPT2" link -o "$B/base.apk" -I "$PLATFORM_JAR" \
    --manifest app/src/main/AndroidManifest.xml \
    -A app/src/main/assets \
    --java "$B/gen" \
    --min-sdk-version 24 --target-sdk-version 37 \
    --version-code 1 --version-name 0.1 \
    "$B/res.zip"

echo "== javac =="
find app/src/main/java -name '*.java' > "$B/sources.txt"
find "$B/gen" -name '*.java' >> "$B/sources.txt"
javac -encoding UTF-8 -source 11 -target 11 -Xlint:-options \
    -cp "$PLATFORM_JAR" -d "$B/classes" @"$B/sources.txt"

echo "== d8 =="
find "$B/classes" -name '*.class' > "$B/classes.txt"
"$D8" --lib "$PLATFORM_JAR" --min-api 24 --release --output "$B/dex" @"$B/classes.txt"

echo "== package =="
cp "$B/base.apk" "$B/unsigned.apk"
mkdir -p "$B/lib/arm64-v8a"
cp app/src/main/jniLibs/arm64-v8a/lib*.so "$B/lib/arm64-v8a/"
python3 - "$B/unsigned.apk" "$B/dex/classes.dex" "$B" <<'PY2'
import os, sys, zipfile
apk, dex, base = sys.argv[1], sys.argv[2], sys.argv[3]
with zipfile.ZipFile(apk, 'a', zipfile.ZIP_DEFLATED) as z:
    z.write(dex, 'classes.dex')
    libdir = os.path.join(base, 'lib')
    for root, _, files in os.walk(libdir):
        for f in files:
            full = os.path.join(root, f)
            rel = os.path.relpath(full, base)
            # native libraries are stored uncompressed and page aligned by zipalign
            info = zipfile.ZipInfo(rel)
            info.compress_type = zipfile.ZIP_STORED
            info.external_attr = 0o100755 << 16
            with open(full, 'rb') as fh:
                z.writestr(info, fh.read())
PY2

echo "== zipalign/sign =="
KS="$ROOT/debug.keystore"
if [ ! -f "$KS" ]; then
  keytool -genkeypair -keystore "$KS" -storetype PKCS12 -storepass android \
      -keypass android -alias dwroot -keyalg RSA -keysize 2048 -validity 10000 \
      -dname "CN=DWRoot Debug" >/dev/null 2>&1
fi
"$ZIPALIGN" -f 4 "$B/unsigned.apk" "$B/aligned.apk"
"$APKSIGNER" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
    --out "$B/DWRoot-0.1-debug.apk" "$B/aligned.apk"
"$APKSIGNER" verify "$B/DWRoot-0.1-debug.apk" >/dev/null
echo "built: $B/DWRoot-0.1-debug.apk"
ls -lh "$B/DWRoot-0.1-debug.apk"
