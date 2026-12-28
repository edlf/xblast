#ifndef BOOTVGAINITIALIZATION_H
#define BOOTVGAINITIALIZATION_H

/* Standard VGA registers */
#define VGA_ATTR_INDEX     0x3C0
#define VGA_ATTR_DATA_W    0x3C0
#define VGA_ATTR_DATA_R    0x3C1
#define VGA_IN_STAT_0      0x3C2 /* read */
#define VGA_MISC_OUT_W     0x3C2 /* write */
#define VGA_ENABLE         0x3C3
#define VGA_SEQ_INDEX      0x3C4
#define VGA_SEQ_DATA       0x3C5
#define VGA_DAC_MASK       0x3C6
#define VGA_DAC_READ_ADDR  0x3C7
#define VGA_DAC_WRITE_ADDR 0x3C8
#define VGA_DAC_DATA       0x3C9
#define VGA_FEATURE_R      0x3CA /* read */
#define VGA_MISC_OUT_R     0x3CC /* read */
#define VGA_GRAPH_INDEX    0x3CE
#define VGA_GRAPH_DATA     0x3CF

#define VGA_IOBASE_MONO  0x3B0
#define VGA_IOBASE_COLOR 0x3D0

#define VGA_CRTC_INDEX_OFFSET 0x04
#define VGA_CRTC_DATA_OFFSET  0x05
#define VGA_IN_STAT_1_OFFSET  0x0A /* read */
#define VGA_FEATURE_W_OFFSET  0x0A /* write */

#define HEAD 0x2000

#define CARD8  unsigned char
#define CARD32 unsigned int

#define MMIO_IN8(base, offset) \
    *(volatile CARD8 *)(((CARD8 *)(base)) + (offset))
#define MMIO_OUT8(base, offset, val) \
    *(volatile CARD8 *)(((CARD8 *)(base)) + (offset)) = (val)
#define MMIO_OUT32(base, offset, val) \
    *(volatile CARD32 *)(void *)(((CARD8 *)(base)) + (offset)) = (val)

#define MMIO_H_OUT8(base, h, offset, val)  MMIO_OUT8(base, (offset) + (h) * HEAD, val)
#define MMIO_H_OUT32(base, h, offset, val) MMIO_OUT32(base, (offset) + (h) * HEAD, val)


/* these assume memory-mapped I/O, and not normal I/O space */
#define NV_WR08(p, i, d) MMIO_OUT8((volatile void *)(p), (i), (d))
#define NV_RD08(p, i)    MMIO_IN8((volatile void *)(p), (i))

#define VGA_WR08(p, i, d) NV_WR08(p, i, d)
#define VGA_RD08(p, i)    NV_RD08(p, i)

#define CRT_INDEX(h) (0x3d4 + (h) * HEAD)
#define CRT_DATA(h)  (0x3d5 + (h) * HEAD)


typedef struct _riva_hw_inst {
    /*
     * Non-FIFO registers.
     */
    volatile unsigned char *PCRTC;
    volatile unsigned char *PRAMDAC;
    volatile unsigned char *PFB;
    volatile unsigned char *PFIFO;
    volatile unsigned char *PGRAPH;
    volatile unsigned char *PEXTDEV;
    volatile unsigned char *PTIMER;
    volatile unsigned char *PMC;
    volatile unsigned char *PRAMIN;
    volatile unsigned char *FIFO;
    volatile unsigned char *CURSOR;
    volatile unsigned char *CURSORPOS;
    volatile unsigned char *VBLANKENABLE;
    volatile unsigned char *VBLANK;

    volatile unsigned char *PCIO;
    volatile unsigned char *PVIO;
    volatile unsigned char *PDIO;
    volatile unsigned char *PVIDEO;
} RIVA_HW_INST;

// function prototypes, not to be called from outside BootVgaInitialization
static void        mapNvMem(RIVA_HW_INST *riva, unsigned char *IOAddress);
static void        NVDisablePalette(RIVA_HW_INST *riva, int head);
static void        NVWriteSeq(RIVA_HW_INST *riva, CARD8 index, CARD8 value);
static void        NVWriteGr(RIVA_HW_INST *riva, CARD8 index, CARD8 value);
static void        NVInitGrSeq(RIVA_HW_INST *riva);
static void        NVInitAttr(RIVA_HW_INST *riva, int head);
static inline void unlockCrtNv(RIVA_HW_INST *riva, int head);
static void        writeCrtNv(RIVA_HW_INST *riva, int head, int reg, unsigned char val);
static void        NVVertIntrEnabled(RIVA_HW_INST *riva, int head);
static void        NVSetFBStart(RIVA_HW_INST *riva, int head, unsigned int dwFBStart);

#endif
