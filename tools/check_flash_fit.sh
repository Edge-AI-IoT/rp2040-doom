#!/bin/sh
# Fail the build if the firmware image overlaps the fixed address the game data
# (doom1.whx) is flashed to. Without this check an overgrown firmware silently
# corrupts the WAD and the game dies at boot with "No WXD at 0x10040000".
#
# usage: check_flash_fit.sh <elf> <wad-address-in-hex>
#
# SPDX-License-Identifier: BSD-3-Clause

set -e

elf=$1
wad=$2

if [ -z "$elf" ] || [ -z "$wad" ]; then
    echo "usage: $0 <elf> <wad-address-in-hex>" >&2
    exit 2
fi

nm=${NM:-arm-none-eabi-nm}

# accept the address with or without a 0x prefix
wad=${wad#0x}

end=$("$nm" "$elf" | awk '/__flash_binary_end$/ {print $1; exit}')
if [ -z "$end" ]; then
    echo "flash-fit: could not find __flash_binary_end in $elf" >&2
    exit 1
fi

endv=$((16#$end))
wadv=$((16#$wad))

if [ "$endv" -gt "$wadv" ]; then
    printf 'ERROR: firmware ends at 0x%x, past the WAD at 0x%x - it would be overwritten (%d bytes too big)\n' \
        "$endv" "$wadv" "$((endv - wadv))" >&2
    printf 'Move the WAD (TINY_WAD_ADDR) higher and reflash the combined image.\n' >&2
    exit 1
fi

printf 'flash-fit: firmware ends at 0x%x, %d KiB free before the WAD at 0x%x\n' \
    "$endv" "$(( (wadv - endv) / 1024 ))" "$wadv"
