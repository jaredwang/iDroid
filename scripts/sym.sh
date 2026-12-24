#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Symbolizes guest addresses against the firmware's shared cache: scripts/sym.sh ADDR...
C="$(dirname "$0")/../work/fw/24B91034/cache/dyld_shared_cache_arm64e_x1"
status=0
for a in "$@"; do
    if symbols=$(ipsw dyld a2s "$C" "$a"); then
        printf '%s ' "$a"
        printf '%s\n' "$symbols" | tail -n 1
    else
        status=1
    fi
done
exit "$status"
