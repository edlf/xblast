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
    uint8_t *pData;
    uint8_t *pBackdrop;
    uint8_t  iconCount;
} JPEG;


void     BootVideoChunkedPrint(const char *szBuffer);
uint32_t BootVideoGetStringTotalWidth(const char *szc);
void     BootVideoClearScreen(JPEG *pJpeg, int nStartLine, int nEndLine);

void     BootVideoJpegBlitBlend(
        uint8_t *pDst,
        uint32_t dst_width,
        JPEG    *pJpeg,
        uint8_t *pFront,
        RGBA     m_rgbaTransparent,
        uint8_t *pBack,
        int      x,
        int      y);

bool BootVideoInitJPEGBackdropBuffer(JPEG *pJpeg);

bool BootVideoLoadDefaultIcons(JPEG *pJpeg);

bool BootVideoJpegUnpackAsRgb(
    uint8_t *pbaJpegFileImage,
    JPEG    *pJpeg,
    int      size);

// Helpers
const char *VideoEncoderName(void);
const char *AvCableName(void);

extern JPEG jpegBackdrop;

#endif /* #ifndef video_h */
