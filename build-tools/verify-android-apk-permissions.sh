#!/usr/bin/env bash
set -euo pipefail

aapt2="$1"
apk="$2"
badging="$("$aapt2" dump badging "$apk")"

if ! grep -Fxq "uses-permission: name='android.permission.ACCESS_NETWORK_STATE'" <<< "$badging"; then
    printf '%s: missing unrestricted android.permission.ACCESS_NETWORK_STATE (required by Qt Android bearer)\n' "$apk" >&2
    exit 1
fi

if grep -Eq "^uses-permission[^:]*: name='android\.permission\.INTERNET'" <<< "$badging"; then
    printf '%s: unexpected android.permission.INTERNET in offline APK\n' "$apk" >&2
    exit 1
fi
