#ifndef _BootVideo_H_
#define _BootVideo_H_

#include <stdint.h>

enum {
    VIDEO_MODE_640x480 = 0,
    VIDEO_MODE_640x576,
    VIDEO_MODE_720x576,
    VIDEO_MODE_800x600,
    VIDEO_MODE_1024x576
};

typedef struct {
    // fill on entry
    int      m_nVideoModeIndex;             // fill on entry to BootVgaInitializationKernel(), eg, VIDEO_MODE_800x600
    uint32_t m_dwFrameBufferStart;          // frame buffer start address, set to zero to use default
    uint8_t* volatile m_pbBaseAddressVideo; // base address of video, usually 0xfd000000
    // filled on exit
    uint32_t width; // everything else filled by BootVgaInitializationKernel() on return
    uint32_t height;
    uint32_t xmargin;
    uint32_t ymargin;
    uint8_t  m_bAvPack;
    double   hoc;
    double   voc;
} CURRENT_VIDEO_MODE_DETAILS;

extern volatile CURRENT_VIDEO_MODE_DETAILS vmode;
extern uint32_t                            video_encoder;
extern uint8_t                             VIDEO_AV_MODE;

// Where and how text is printed
extern volatile uint32_t                   VIDEO_CURSOR_POSX;
extern volatile uint32_t                   VIDEO_CURSOR_POSY;
extern volatile uint32_t                   VIDEO_ATTR;

// In pixels, where new lines start after the margin of the video mode. Clearing the screen sets the one of the pages, so
// that they line up with the titles of the menus. What positions its own text sets it to 0 after that.
#define PAGE_MARGIN 44
extern volatile uint32_t VIDEO_LEFT_MARGIN;

// Global for convenience.
extern uint8_t*          videosavepage;

void                     BootVgaInitializationKernelNG(CURRENT_VIDEO_MODE_DETAILS* pvmode);

#endif // _BootVideo_H_
