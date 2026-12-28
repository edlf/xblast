#ifndef video_h
#define video_h

#include <stdbool.h>
#include <stdint.h>

typedef uint32_t RGBA; // LSB=R -> MSB = A

// The backdrop buffer has to cover the widest and tallest video modes
#define BACKDROP_WIDTH  1280
#define BACKDROP_HEIGHT 768

#define ICON_WIDTH  64
#define ICON_HEIGHT 64

// video helpers
typedef struct {
    unsigned char *pData;
    unsigned char *pBackdrop;
    unsigned char  iconCount;
} JPEG;


void         BootVideoChunkedPrint(const char *szBuffer);
unsigned int BootVideoGetStringTotalWidth(const char *szc);
void         BootVideoClearScreen(JPEG *pJpeg, int nStartLine, int nEndLine);

void         BootVideoJpegBlitBlend(
            unsigned char *pDst,
            unsigned int   dst_width,
            JPEG          *pJpeg,
            unsigned char *pFront,
            RGBA           m_rgbaTransparent,
            unsigned char *pBack,
            int            x,
            int            y);

bool BootVideoInitJPEGBackdropBuffer(JPEG *pJpeg);

bool BootVideoLoadDefaultIcons(JPEG *pJpeg);

bool BootVideoJpegUnpackAsRgb(
    unsigned char *pbaJpegFileImage,
    JPEG          *pJpeg,
    int            size);

// Helpers
const char *VideoEncoderName(void);
const char *AvCableName(void);

extern JPEG jpegBackdrop;

#endif /* #ifndef video_h */
