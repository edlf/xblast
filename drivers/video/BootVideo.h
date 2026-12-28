#ifndef _BootVideo_H_
#define _BootVideo_H_

enum {
    VIDEO_MODE_640x480 = 0,
    VIDEO_MODE_640x576,
    VIDEO_MODE_720x576,
    VIDEO_MODE_800x600,
    VIDEO_MODE_1024x576
};

typedef struct {
    // fill on entry
    int          m_nVideoModeIndex;               // fill on entry to BootVgaInitializationKernel(), eg, VIDEO_MODE_800x600
    unsigned int m_dwFrameBufferStart;            // frame buffer start address, set to zero to use default
    unsigned char *volatile m_pbBaseAddressVideo; // base address of video, usually 0xfd000000
    // filled on exit
    unsigned int  width; // everything else filled by BootVgaInitializationKernel() on return
    unsigned int  height;
    unsigned int  xmargin;
    unsigned int  ymargin;
    unsigned char m_bAvPack;
    double        hoc;
    double        voc;
} CURRENT_VIDEO_MODE_DETAILS;

extern volatile CURRENT_VIDEO_MODE_DETAILS vmode;
extern unsigned int                        video_encoder;
extern unsigned char                       VIDEO_AV_MODE;

// Where and how text is printed
extern volatile unsigned int               VIDEO_CURSOR_POSX;
extern volatile unsigned int               VIDEO_CURSOR_POSY;
extern volatile unsigned int               VIDEO_ATTR;

// Global for convenience.
extern unsigned char                      *videosavepage;

void                                       BootVgaInitializationKernelNG(CURRENT_VIDEO_MODE_DETAILS *pvmode);

#endif // _BootVideo_H_
