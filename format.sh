#!/bin/bash
# Formats all our code. What comes from other projects is left out, so it can still be compared with the original.

cd "$(dirname "$0")" || exit 1

git ls-files -z --cached --others --exclude-standard -- '*.c' '*.cpp' '*.h' \
    ':!lwip-*' \
    ':!xbedump' \
    ':!etherboot/arch' \
    ':!etherboot/drivers' \
    ':!include/linux' | xargs -0 clang-format "${@:--i}"
