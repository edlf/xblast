#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later

# Makes a 2MB image of the whole flash chip of a Xenium or OpenXenium, for "Write a Raw 2MB Flash Dump" of Xenium-Tools.
# XBlast OS goes to the main and recovery banks, the user banks are empty. Run "make" first.
# Usage: scripts/makeXeniumImage.sh [256KB image] [2MB image]

set -eu

output="$(dirname "$0")/../output"
input="${1:-$output/XBlast OS.bin}"
image="${2:-$output/XBlast OS 2MB.bin}"

if [ ! -f "$input" ]; then
    echo "$input not found. Run \"make\" first." >&2
    exit 1
fi
if [ "$(wc -c < "$input")" -ne 262144 ]; then
    echo "$input isn't a 256KB image." >&2
    exit 1
fi
if [ "$input" -ef "$image" ]; then
    echo "The 2MB image can't replace the 256KB one." >&2
    exit 1
fi

trap 'rm -f "$image.tmp"' EXIT
{
    head -c 1572864 /dev/zero | LC_ALL=C tr '\0' '\377' # 0x000000: user banks, and where XeniumOS was
    cat "$input"                                        # 0x180000: main bank
    cat "$input"                                        # 0x1C0000: recovery bank
} > "$image.tmp"

if [ "$(wc -c < "$image.tmp")" -ne 2097152 ]; then
    echo "The image doesn't have the right size." >&2
    exit 1
fi
mv "$image.tmp" "$image"
echo "Created $image"
echo "It replaces everything on the chip, also the other BIOSes and the EEPROM backup. Dump the flash first."
