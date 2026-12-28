#!/bin/bash
# Formats all our code. What comes from other projects is left out, so it can still be compared with the original.

cd "$(dirname "$0")" || exit 1

git ls-files -z --cached --others --exclude-standard -- '*.c' '*.cpp' '*.h' \
    ':!lwip-*' \
    ':!pc_tools/xbedump' \
    ':!drivers/ethernet/forcedeth.c' \
    ':!drivers/ethernet/xbox.c' \
    ':!drivers/ethernet/include/io.h' \
    ':!drivers/ethernet/include/stdint.h' \
    ':!drivers/usb/core/usb.h' \
    ':!drivers/usb/core/usb_ch9.h' | xargs -0 clang-format "${@:--i}"
