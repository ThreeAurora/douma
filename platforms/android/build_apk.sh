#!/usr/bin/env bash
set -euo pipefail

# Build Douma Android ARM64 Xposed/LSPosed/NPatch module APK.
# Requires: ANDROID_SDK_ROOT (or ANDROID_HOME), ANDROID_NDK_HOME, javac, cmake, ninja.

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ANDROID_DIR="$ROOT/platforms/android"
OUT_DIR="${1:-$ROOT/dist/android}"
BUILD_DIR="$ROOT/build/android-apk"

SDK="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [[ -z "$SDK" || -z "$NDK" ]]; then
    echo "Error: ANDROID_SDK_ROOT and ANDROID_NDK_HOME must be set." >&2
    exit 1
fi

BT="$(ls -d "$SDK"/build-tools/* 2>/dev/null | sort -V | tail -n 1)"
PLATFORM="$(find "$SDK/platforms" -maxdepth 2 -name android.jar 2>/dev/null | sort -V | tail -n 1)"
if [[ -z "$BT" || -z "$PLATFORM" ]]; then
    echo "Error: Android build-tools or android.jar not found under $SDK" >&2
    exit 1
fi

mkdir -p "$BUILD_DIR" "$OUT_DIR"
python3 "$ROOT/tools/android_manifest.py" "$ANDROID_DIR/AndroidManifest.xml" "$BUILD_DIR/AndroidManifest.xml"
# Steps below cd into the build directory, so pin OUT_DIR to an absolute path first.
OUT_DIR="$(cd "$OUT_DIR" && pwd)"

echo "[1/6] Building libdouma_android.so (arm64-v8a) via NDK"
cmake -S "$ROOT" -B "$BUILD_DIR/native" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-26 \
    -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF \
    -DDOUMA_WINDOWS_ADAPTER=OFF \
    -DDOUMA_ANDROID_ADAPTER=ON
cmake --build "$BUILD_DIR/native" --target douma_android --parallel

SO_RAW="$BUILD_DIR/native/libdouma_android.so"
if [[ ! -f "$SO_RAW" ]]; then
    echo "Error: $SO_RAW was not produced" >&2
    exit 1
fi
SO_PATH="$BUILD_DIR/libdouma_android.so"
cp "$SO_RAW" "$SO_PATH"
STRIP_BIN="$(find "$NDK/toolchains/llvm/prebuilt" -maxdepth 3 -name llvm-strip 2>/dev/null | head -n 1 || true)"
if [[ -n "$STRIP_BIN" && -x "$STRIP_BIN" ]]; then
    "$STRIP_BIN" --strip-unneeded "$SO_PATH"
fi

echo "[2/6] Resolving compile-only Xposed API jar (api-82.jar)"
XPOSED_JAR="${XPOSED_API_JAR:-$BUILD_DIR/api-82.jar}"
if [[ ! -f "$XPOSED_JAR" ]]; then
    # The artifact only lived on JCenter, which is gone; Maven Central returns 404.
    # Try mirrors in order and fail clearly if none has it.
    fetched=0
    for url in \
        "https://maven.aliyun.com/repository/public/de/robv/android/xposed/api/82/api-82.jar" \
        "https://repo1.maven.org/maven2/de/robv/android/xposed/api/82/api-82.jar"; do
        if curl -fsSL --retry 3 -o "$XPOSED_JAR" "$url"; then
            fetched=1
            break
        fi
        rm -f "$XPOSED_JAR"
    done
    if [[ "$fetched" != "1" ]]; then
        echo "Error: failed to download api-82.jar (de.robv.android.xposed:api:82); set XPOSED_API_JAR to a local copy." >&2
        exit 1
    fi
fi

echo "[3/6] Compiling resources and AndroidManifest.xml"
rm -rf "$BUILD_DIR/res" "$BUILD_DIR/classes" "$BUILD_DIR/dex" "$BUILD_DIR/apk"
mkdir -p "$BUILD_DIR/res" "$BUILD_DIR/classes" "$BUILD_DIR/dex" "$BUILD_DIR/apk"
"$BT/aapt2" compile --dir "$ANDROID_DIR/res" -o "$BUILD_DIR/res/compiled.zip"
"$BT/aapt2" link -I "$PLATFORM" -o "$BUILD_DIR/apk/base.apk" \
    --manifest "$BUILD_DIR/AndroidManifest.xml" \
    --min-sdk-version 26 --target-sdk-version 34 \
    "$BUILD_DIR/res/compiled.zip"

echo "[4/6] Compiling Java sources and generating classes.dex (excluding Xposed API)"
javac -encoding UTF-8 -source 8 -target 8 -nowarn \
    -cp "$XPOSED_JAR:$PLATFORM" \
    -d "$BUILD_DIR/classes" \
    "$ANDROID_DIR"/java/com/douma/android/*.java
"$BT/d8" --lib "$PLATFORM" --min-api 26 --output "$BUILD_DIR/dex" \
    $(find "$BUILD_DIR/classes" -name '*.class')

if "$BT/dexdump" "$BUILD_DIR/dex/classes.dex" 2>/dev/null | grep -q 'Class descriptor.*de/robv/android/xposed'; then
    echo "Error: Xposed API classes leaked into classes.dex" >&2
    exit 1
fi

echo "[5/6] Packaging APK with uncompressed resources.arsc and arm64-v8a libdouma_android.so"
cd "$BUILD_DIR/apk"
unzip -o -q base.apk
rm -f base.apk "$BUILD_DIR/unsigned.apk" "$BUILD_DIR/aligned.apk"
cp "$BUILD_DIR/dex/classes.dex" .
mkdir -p assets lib/arm64-v8a
cp "$ANDROID_DIR/assets/xposed_init" assets/
if [[ -n "${DOUMA_DATA_DIR:-}" && -f "$DOUMA_DATA_DIR/code_table.txt" ]]; then
    mkdir -p assets/douma
    cp "$DOUMA_DATA_DIR/code_table.txt" assets/douma/
    if [[ -f "$DOUMA_DATA_DIR/aux1.tsv" ]]; then
        cp "$DOUMA_DATA_DIR/aux1.tsv" assets/douma/
    fi
fi
cp "$SO_PATH" lib/arm64-v8a/libdouma_android.so

# Android 11+ (targetSdk >= 30) requires resources.arsc to be STORED (-0) and 4-byte aligned,
# and .so must be STORED (-0) and page-aligned (16 KiB on Android 15+) for direct mmap loading.
zip -r -q "$BUILD_DIR/unsigned.apk" . -x 'lib/*' 'resources.arsc'
zip -0 -q "$BUILD_DIR/unsigned.apk" resources.arsc lib/arm64-v8a/libdouma_android.so

echo "[6/6] Aligning and signing APK"
if ! "$BT/zipalign" -f -P 16 4 "$BUILD_DIR/unsigned.apk" "$BUILD_DIR/aligned.apk" 2>/dev/null; then
    "$BT/zipalign" -f -p 4 "$BUILD_DIR/unsigned.apk" "$BUILD_DIR/aligned.apk"
fi

# The tag-only signing step receives the release secrets separately.
if [[ "${DOUMA_DEFER_SIGNING:-}" == 1 ]]; then
    cp "$SO_PATH" "$OUT_DIR/libdouma_android.so"
    exit 0
fi

KEYSTORE="${DOUMA_ANDROID_KEYSTORE:-$BUILD_DIR/debug.keystore}"
KS_PASS="${DOUMA_ANDROID_KS_PASS:-android}"
KEY_PASS="${DOUMA_ANDROID_KEY_PASS:-android}"
if [[ ! -f "$KEYSTORE" ]]; then
    if [[ -n "${DOUMA_ANDROID_KEYSTORE:-}" ]]; then
        echo "Configured keystore missing" >&2
        exit 1
    fi
    keytool -genkeypair -v -keystore "$KEYSTORE" -storepass "$KS_PASS" \
        -alias douma -keypass "$KEY_PASS" -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Douma,OU=Android,O=Douma,L=NA,ST=NA,C=CN" >/dev/null 2>&1
fi

APK_OUT="$OUT_DIR/Douma-android-arm64.apk"
export KS_PASS KEY_PASS
"$BT/apksigner" sign --ks "$KEYSTORE" --ks-pass env:KS_PASS --key-pass env:KEY_PASS \
    --out "$APK_OUT" "$BUILD_DIR/aligned.apk"
"$BT/apksigner" verify "$APK_OUT"
cp "$SO_PATH" "$OUT_DIR/libdouma_android.so"

ls -lh "$APK_OUT" "$OUT_DIR/libdouma_android.so"
