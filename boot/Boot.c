// SPDX-License-Identifier: GPL-2.0-or-later

#include "stdint.h"

uint32_t          cromwell_config;
uint32_t          cromwell_retryload;
uint32_t          cromwell_2blversion;
uint32_t          cromwell_2blsize;

uint32_t          xbox_ram;

uint32_t          video_encoder;

volatile uint32_t VIDEO_CURSOR_POSX;
volatile uint32_t VIDEO_CURSOR_POSY;
volatile uint32_t VIDEO_LEFT_MARGIN;
volatile uint32_t VIDEO_ATTR;
volatile uint32_t BIOS_TICK_COUNT;
volatile uint32_t DVD_TRAY_STATE;

uint8_t           VIDEO_AV_MODE;

uint8_t*          videosavepage;
