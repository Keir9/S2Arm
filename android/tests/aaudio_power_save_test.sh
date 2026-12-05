#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 宿主单测：AAudio 省电模式（POWER_SAVING + SHARED + USAGE_MEDIA/MUSIC + 缓冲钳位 + 自动回退）。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d "${S2A_CONTRIB_TMP:-${S2A_HOST_OUT_ROOT:-${TMPDIR:-/tmp}}}/s2a-aaudio-power-save.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
"${CC:-cc}" -std=c11 -O1 -Wall -Wextra -Werror -UNDEBUG \
    -I "$repo/android/tests/aaudio_stubs" -I "$repo/android/native" \
    "$repo/android/tests/aaudio_power_save_test.c" \
    "$repo/android/native/aaudio_sink.c" "$repo/android/native/pcm_ring.c" \
    -o "$out/aaudio_power_save_test" -lm -pthread
"$out/aaudio_power_save_test"
