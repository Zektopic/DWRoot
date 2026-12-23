#!/usr/bin/env bash
# Build the standalone M21 OC APK without Gradle (aapt2 + javac + d8 + zipalign + apksigner).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/android-sdk}}"
BT="${BUILD_TOOLS:-$SDK/build-tools/37.0.0}"
PLATFORM_JAR="${ANDROID_JAR:-$SDK/platforms/android-37.0/android.jar}"
JAVA_HOME="${JAVA_HOME:-$HOME/jdk}"
export PATH="$JAVA_HOME/bin:$PATH"

AAPT2="$BT/aapt2"; D8="$BT/d8"; ZIPALIGN="$BT/zipalign"; APKSIGNER="$BT/apksigner"
[ -x "$AAPT2" ] || { echo "aapt2 not found: $AAPT2" >&2; exit 1; }
[ -f "$PLATFORM_JAR" ] || { echo "android.jar not found: $PLATFORM_JAR" >&2; exit 1; }

B="$ROOT/out/build"
rm -rf "$B"; mkdir -p "$B/gen" "$B/classes" "$B/dex" "$B/lib/arm64-v8a"

echo "== aapt2 link =="
"$AAPT2" link -o "$B/base.apk" -I "$PLATFORM_JAR" \
    --manifest app/src/main/AndroidManifest.xml \
    --java "$B/gen" \
    --min-sdk-version 28 --target-sdk-version 37 \
    --version-code 1 --version-name 1.0

echo "== javac =="
find app/src/main/java -name '*.java' > "$B/sources.txt"
cat >> "$B/sources.txt" <<EOF
$B/gen/com/zektopic/m21oc/R.java
EOF
javac -encoding UTF-8 -source 11 -target 11 -Xlint:-options \
    -cp "$PLATFORM_JAR" -d "$B/classes" @"$B/sources.txt"

echo "== d8 =="
find "$B/classes" -name '*.class' > "$B/classes.txt"
"$D8" --lib "$PLATFORM_JAR" --min-api 28 --release --output "$B/dex" @"$B/classes.txt"

echo "== package =="
cp "$B/base.apk" "$B/unsigned.apk"
cp app/src/main/jniLibs/arm64-v8a/libdcengine.so "$B/lib/arm64-v8a/libdcengine.so"
python3 - "$B/unsigned.apk" "$B/dex/classes.dex" "$B" <<'PY'
import os, sys, zipfile
apk, dex, base = sys.argv[1], sys.argv[2], sys.argv[3]
with zipfile.ZipFile(apk, 'a', zipfile.ZIP_DEFLATED) as z:
    z.write(dex, 'classes.dex')
    full = os.path.join(base, 'lib', 'arm64-v8a', 'libdcengine.so')
    info = zipfile.ZipInfo('lib/arm64-v8a/libdcengine.so')
    info.compress_type = zipfile.ZIP_STORED
    info.external_attr = 0o100755 << 16
    with open(full, 'rb') as fh:
        z.writestr(info, fh.read())
PY

echo "== align/sign =="
KS="$ROOT/out/m21oc-debug.keystore"
if [ ! -f "$KS" ]; then
  keytool -genkeypair -keystore "$KS" -storetype PKCS12 -storepass android \
      -keypass android -alias m21oc -keyalg RSA -keysize 2048 -validity 10000 \
      -dname "CN=M21 OC Debug" >/dev/null 2>&1
fi
"$ZIPALIGN" -f 4 "$B/unsigned.apk" "$B/aligned.apk"
"$APKSIGNER" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
    --out "$ROOT/out/M21OC.apk" "$B/aligned.apk"
"$APKSIGNER" verify "$ROOT/out/M21OC.apk" >/dev/null
echo "built: $ROOT/out/M21OC.apk"
ls -lh "$ROOT/out/M21OC.apk"
