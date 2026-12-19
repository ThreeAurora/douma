#!/usr/bin/env bash
set -euo pipefail
: "${DOUMA_ANDROID_KEYSTORE_BASE64:?Missing Android release keystore}"
: "${DOUMA_ANDROID_KS_PASS:?Missing keystore password}"
export DOUMA_ANDROID_KEY_PASS="${DOUMA_ANDROID_KEY_PASS:-$DOUMA_ANDROID_KS_PASS}"
sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:?Missing Android SDK}}"
signer=$(find "$sdk/build-tools" -name apksigner | sort -V | tail -n 1)
[[ -x "$signer" ]] || { echo "Missing apksigner" >&2; exit 1; }

umask 077
key=$(mktemp "${RUNNER_TEMP:-/tmp}/douma-sign.XXXXXXXX")
trap 'rm -f "$key"' EXIT
printf '%s' "$DOUMA_ANDROID_KEYSTORE_BASE64" | base64 --decode > "$key"
unset DOUMA_ANDROID_KEYSTORE_BASE64
"$signer" sign --ks "$key" --ks-key-alias "${DOUMA_ANDROID_KEY_ALIAS:-douma}" \
    --ks-pass env:DOUMA_ANDROID_KS_PASS --key-pass env:DOUMA_ANDROID_KEY_PASS \
    --out "$2" "$1"
report=$("$signer" verify --print-certs "$2")
printf '%s\n' "$report"
if [[ -n "${DOUMA_EXPECTED_CERT_SHA256:-}" ]]; then
    actual=$(awk '/^(Signer #[0-9]+|V[0-9]+(\.[0-9]+)? Signer:) certificate SHA-256 digest:/ {print $NF}' <<< "$report")
    if [[ "${actual,,}" != "${DOUMA_EXPECTED_CERT_SHA256,,}" ]]; then
        echo "Unexpected Android release certificate" >&2
        exit 1
    fi
fi
