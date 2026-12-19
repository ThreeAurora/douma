#!/usr/bin/env bash
set -euo pipefail

# Build an out-of-the-box integrated Android APK by embedding Douma-android-arm64.apk
# into an official Doubao IME Android APK via NPatch CLI (--embed mode).
#
# Licensing & authorization notice:
#   - NPatch (7723mod/NPatch) is licensed under GPL-3.0.
#   - Official Doubao IME APK is proprietary software; only redistribute integrated APKs
#     when you hold the required authorization and satisfy platform & license requirements.

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NPATCH_VERSION="v1.1.0"
NPATCH_URL="https://github.com/7723mod/NPatch/releases/download/${NPATCH_VERSION}/jar-v1.1.0-857-release.jar"
NPATCH_SHA256="903f5899f710fe920d2a48035f91d0b2a1f86eee86fcff53618ea9f9bd0b6a3d"

BASE_APK=""
MODULE_APK=""
OUTPUT_APK=""
NPATCH_JAR="${DOUMA_NPATCH_JAR:-}"
SIGBYPASS_LEVEL="${DOUMA_NPATCH_SIGBYPASS_LEVEL:-1}"
DEFER_SIGNING="${DOUMA_DEFER_SIGNING:-0}"
SKIP_VERIFY=0
REQUIRE_DATA=0
REQUIRE_16K=0

usage() {
    cat <<'EOF'
Usage: build_android_integrated.sh --base <doubao.apk> --module <Douma-android-arm64.apk> --output <out.apk> [options]

Options:
  --base <path>          Official Doubao IME Android APK (e.g. 1.5.10 arm64)
  --module <path>        Built Douma module APK (Douma-android-arm64.apk)
  --output <path>        Output path for integrated APK
  --npatch-jar <path>    Local NPatch CLI jar (auto-downloaded & SHA256-verified if omitted)
  --sigbypasslv <0-4>    NPatch signature bypass level (default: 1)
  --defer-signing        Leave output ready for tools/sign_android_release.sh
  --require-data         Require built-in code_table.txt & aux1.tsv during verification
  --require-16k          Require 16 KiB page alignment for embedded libdouma_android.so
  --skip-verify          Skip verify_android_apk.py check
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --base) BASE_APK="$2"; shift 2 ;;
        --module) MODULE_APK="$2"; shift 2 ;;
        --output) OUTPUT_APK="$2"; shift 2 ;;
        --npatch-jar) NPATCH_JAR="$2"; shift 2 ;;
        --sigbypasslv) SIGBYPASS_LEVEL="$2"; shift 2 ;;
        --defer-signing) DEFER_SIGNING=1; shift ;;
        --require-data) REQUIRE_DATA=1; shift ;;
        --require-16k) REQUIRE_16K=1; shift ;;
        --skip-verify) SKIP_VERIFY=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Error: unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [[ -z "$BASE_APK" || -z "$MODULE_APK" || -z "$OUTPUT_APK" ]]; then
    echo "Error: --base, --module, and --output are required." >&2
    usage >&2
    exit 2
fi
if [[ ! -f "$BASE_APK" ]]; then
    echo "Error: base APK not found: $BASE_APK" >&2
    exit 1
fi
if [[ ! -f "$MODULE_APK" ]]; then
    echo "Error: module APK not found: $MODULE_APK" >&2
    exit 1
fi
if [[ ! "$SIGBYPASS_LEVEL" =~ ^[0-4]$ ]]; then
    echo "Error: --sigbypasslv must be an integer between 0 and 4 (got: $SIGBYPASS_LEVEL)" >&2
    exit 2
fi

if ! command -v java >/dev/null 2>&1; then
    echo "Error: java is required to run NPatch CLI." >&2
    exit 1
fi

WORK_DIR="$(mktemp -d "${RUNNER_TEMP:-/tmp}/douma-npatch.XXXXXXXX")"
trap 'rm -rf "$WORK_DIR"' EXIT

if [[ -z "$NPATCH_JAR" ]]; then
    NPATCH_JAR="$ROOT/build/android-integrated/npatch-${NPATCH_VERSION}.jar"
    mkdir -p "$(dirname "$NPATCH_JAR")"
    if [[ ! -f "$NPATCH_JAR" ]]; then
        echo "[1/4] Downloading NPatch CLI ${NPATCH_VERSION}"
        curl --fail --silent --show-error --location --retry 3 \
            --output "$NPATCH_JAR.tmp" "$NPATCH_URL"
        mv "$NPATCH_JAR.tmp" "$NPATCH_JAR"
    fi
    echo "[1/4] Verifying NPatch CLI SHA-256"
    printf '%s  %s\n' "$NPATCH_SHA256" "$NPATCH_JAR" | sha256sum --check
elif [[ ! -f "$NPATCH_JAR" ]]; then
    echo "Error: specified NPatch jar not found: $NPATCH_JAR" >&2
    exit 1
fi

echo "[2/4] Embedding Douma module into official Doubao APK via NPatch (sigbypasslv=${SIGBYPASS_LEVEL})"
java -jar "$NPATCH_JAR" \
    --force \
    --embed "$MODULE_APK" \
    --sigbypasslv "$SIGBYPASS_LEVEL" \
    --outputLog false \
    --output "$WORK_DIR" \
    "$BASE_APK"

PATCHED_APK="$(find "$WORK_DIR" -maxdepth 1 -name '*-npatched.apk' | head -n 1 || true)"
if [[ -z "$PATCHED_APK" || ! -f "$PATCHED_APK" ]]; then
    echo "Error: NPatch did not produce an *-npatched.apk output in $WORK_DIR" >&2
    exit 1
fi

mkdir -p "$(dirname "$OUTPUT_APK")"

if [[ "$DEFER_SIGNING" == "1" ]]; then
    echo "[3/4] Deferring release signing (caller will run tools/sign_android_release.sh)"
    cp "$PATCHED_APK" "$OUTPUT_APK"
elif [[ -n "${DOUMA_ANDROID_KEYSTORE:-}" ]]; then
    echo "[3/4] Signing integrated APK with configured local keystore"
    SDK="${ANDROID_SDK_ROOT:-${ANDROID_HOME:?ANDROID_SDK_ROOT or ANDROID_HOME required for custom keystore signing}}"
    SIGNER="$(find "$SDK/build-tools" -name apksigner | sort -V | tail -n 1)"
    [[ -x "$SIGNER" ]] || { echo "Error: apksigner not found under $SDK" >&2; exit 1; }
    export DOUMA_ANDROID_KS_PASS="${DOUMA_ANDROID_KS_PASS:?Missing DOUMA_ANDROID_KS_PASS}"
    export DOUMA_ANDROID_KEY_PASS="${DOUMA_ANDROID_KEY_PASS:-$DOUMA_ANDROID_KS_PASS}"
    "$SIGNER" sign --ks "$DOUMA_ANDROID_KEYSTORE" \
        --ks-key-alias "${DOUMA_ANDROID_KEY_ALIAS:-douma}" \
        --ks-pass env:DOUMA_ANDROID_KS_PASS \
        --key-pass env:DOUMA_ANDROID_KEY_PASS \
        --out "$OUTPUT_APK" "$PATCHED_APK"
    "$SIGNER" verify --print-certs "$OUTPUT_APK"
else
    echo "[3/4] Using NPatch test signature for non-release build"
    cp "$PATCHED_APK" "$OUTPUT_APK"
fi

if [[ "$SKIP_VERIFY" != "1" ]]; then
    echo "[4/4] Verifying integrated APK structure"
    verify_args=(--mode integrated)
    [[ "$REQUIRE_DATA" == "1" ]] && verify_args+=(--require-data)
    [[ "$REQUIRE_16K" == "1" ]] && verify_args+=(--require-16k)
    [[ "$DEFER_SIGNING" != "1" ]] && verify_args+=(--require-signed)
    python3 "$ROOT/tools/verify_android_apk.py" "${verify_args[@]}" "$OUTPUT_APK"
fi

ls -lh "$OUTPUT_APK"
