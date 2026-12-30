// SPDX-License-Identifier: GPL-2.0-or-later

#include "stdint.h"

uint32_t          start_mode;

uint32_t          xbox_ram;

uint32_t          video_encoder;

volatile uint32_t textX;
volatile uint32_t textY;
volatile uint32_t textLeftMargin;
volatile uint32_t textColor;
volatile uint32_t msCount;

uint8_t           avPack;
