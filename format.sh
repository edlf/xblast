#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Formats all our code. What comes from other projects is left out, so it can still be compared with the original.

cd "$(dirname "$0")" || exit 1

git ls-files -z --cached --others --exclude-standard -- '*.c' '*.cpp' '*.h' \
    ':!lwip-*' \
    ':!pc_tools/xbedump' | xargs -0 clang-format "${@:--i}"
