// SPDX-License-Identifier: GPL-1.0-or-later

/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 */

#ifndef USB_HOST_OHCI_H_
#define USB_HOST_OHCI_H_

/* Only for the files of this folder. What the rest of the USB code uses is in hcd.h. */

#include "drivers/usb/core/hcd.h"
#include <stdbool.h>
#include <stdint.h>


/*
 * OHCI Endpoint Descriptor (ED) ... holds TD queue
 * See OHCI spec, section 4.2
 *
 * This is a "Queue Head" for those transfers, which is why
 * both EHCI and UHCI call similar structures a "QH".
 */
struct ed {
    /* first fields are hardware-specified, le32 */
    uint32_t         hwINFO;   /* endpoint config bitmap, ED_* */
    uint32_t         hwTailP;  /* tail of TD list */
    uint32_t         hwHeadP;  /* head of TD list (hc r/w), with ED_C and ED_H */
    uint32_t         hwNextED; /* next ED in list */

    /* rest are purely for the driver's use */
    uint32_t         dma;   /* addr of ED */
    struct td*       dummy; /* next TD to activate */

    /* host's view of schedule */
    struct ed*       ed_next; /* on schedule or rm_list */
    struct ed*       ed_prev; /* for non-interrupt EDs */
    struct list_head td_list; /* "shadow list" of our TDs */

    /* create --> IDLE --> OPER --> ... --> IDLE --> destroy
     * usually:  OPER --> UNLINK --> (IDLE | OPER) --> ...
     * some special cases :  OPER --> IDLE ...
     */
    enum {
        ED_IDLE,   /* NOT linked to HC */
        ED_UNLINK, /* being unlinked from hc */
        ED_OPER,   /* IS linked to hc */
    } state;

    uint8_t  type; /* PIPE_{BULK,...} */

    /* periodic scheduling params (for intr) */
    uint8_t  branch;   /* The first frame it's in */
    uint16_t interval; /* and the number of frames until the next one */
    uint16_t load;     /* Microseconds of the frame that it can take */

    /* HC may see EDs on rm_list until next frame (frame_no == tick) */
    uint16_t tick;
} __attribute__((aligned(16)));

/* hwINFO. The lowest bits are the address of the device. */
#define ED_NUMBER_SHIFT     7 /* number of the endpoint */
#define ED_OUT              (0x01 << 11)
#define ED_IN               (0x02 << 11)
#define ED_LOWSPEED         (1 << 13)
#define ED_SKIP             (1 << 14)
#define ED_MAX_PACKET_SHIFT 16
#define ED_DEQUEUE          (1 << 27) /* only for the driver */

/* hwHeadP */
#define ED_H 0x01 /* halted */
#define ED_C 0x02 /* toggle carry */


/*
 * OHCI Transfer Descriptor (TD) ... one per transfer segment
 * See OHCI spec, section 4.3.1 (general = control/bulk/interrupt)
 */
struct td {
    /* first fields are hardware-specified, le32 */
    uint32_t         hwINFO;   /* transfer info bitmask, TD_* */
    uint32_t         hwCBP;    /* Current Buffer Pointer (or 0) */
    uint32_t         hwNextTD; /* Next TD Pointer */
    uint32_t         hwBE;     /* Memory Buffer End Pointer */

    /* rest are purely for the driver's use */
    uint8_t          index;
    struct ed*       ed;
    struct td*       td_hash; /* dma-->td hashtable */
    struct td*       next_dl_td;
    struct urb*      urb;

    uint32_t         td_dma;   /* addr of this TD */
    uint32_t         data_dma; /* addr of data it points to */

    struct list_head td_list;   /* "shadow list", TDs on same ED */
} __attribute__((aligned(32))); /* c/b/i need 16; only iso needs 32 */

#define TD_MASK ((uint32_t)~0x1f) /* strip hw status in low addr bits */

/* It could be 8K, but only if the buffer starts at a multiple of 4K */
#define TD_MAX_LENGTH 4096

/* hwINFO */
#define TD_DONE         0x00020000 /* retired to donelist, only for the driver */
#define TD_R            0x00040000 /* round: short packets OK? */
#define TD_DP           0x00180000 /* direction/pid */
#define TD_DP_SETUP     0x00000000 /* SETUP pid */
#define TD_DP_OUT       0x00080000 /* OUT pid */
#define TD_DP_IN        0x00100000 /* IN pid */
#define TD_DI_LATE      0x00C00000 /* Up to 6 frames can pass before the interrupt */
#define TD_T_TOGGLE     0x00000000 /* uses ED_C */
#define TD_T_DATA0      0x02000000 /* DATA0 */
#define TD_T_DATA1      0x03000000 /* DATA1 */
#define TD_CC           0xf0000000 /* condition code */
#define TD_CC_GET(info) ((info) >> 28 & 0x0f)


/*
 * Hardware transfer status codes -- CC from td->hwINFO
 */
#define TD_CC_NOERROR      0x00
#define TD_CC_STALL        0x04
#define TD_DATAUNDERRUN    0x09
#define TD_CC_NOT_ACCESSED 0x0E /* This one and 0x0F: the controller didn't get to it */


/*
 * The HCCA (Host Controller Communications Area) is a 256 byte
 * structure defined section 4.4.1 of the OHCI spec. The HC is
 * told the base address of it.  It must be 256-byte aligned.
 */
#define NUM_INTS 32

struct ohci_hcca {
    uint32_t int_table[NUM_INTS]; /* periodic schedule */
    uint16_t frame_no;            /* current frame number */
    uint16_t pad1;                /* set to 0 on each frame_no change */
    uint32_t done_head;           /* info returned for an interrupt */
    uint8_t  reserved_for_hc[116];
    uint8_t  what[4]; /* spec only identifies 252 bytes :) */
} __attribute__((aligned(256)));


/*
 * This is the structure of the OHCI controller's memory mapped I/O region.
 * You must use readl() and writel() (in hcd.h) to access these fields!!
 * Layout is in section 7 (and appendix B) of the spec.
 */
struct ohci_regs {
    /* control and status registers (section 7.1) */
    uint32_t revision;
    uint32_t control;
    uint32_t cmdstatus;
    uint32_t intrstatus;
    uint32_t intrenable;
    uint32_t intrdisable;

    /* memory pointers (section 7.2) */
    uint32_t hcca;
    uint32_t ed_periodcurrent;
    uint32_t ed_controlhead;
    uint32_t ed_controlcurrent;
    uint32_t ed_bulkhead;
    uint32_t ed_bulkcurrent;
    uint32_t donehead;

    /* frame counters (section 7.3) */
    uint32_t fminterval;
    uint32_t fmremaining;
    uint32_t fmnumber;
    uint32_t periodicstart;
    uint32_t lsthresh;

    /* Root hub ports (section 7.4) */
    struct ohci_roothub_regs {
        uint32_t a;
        uint32_t b;
        uint32_t status;
#define MAX_ROOT_PORTS 15 /* maximum OHCI root hub ports (RH_A_NDP) */
        uint32_t portstatus[MAX_ROOT_PORTS];
    } roothub;

    /* and optional "legacy support" registers (appendix B) at 0x0100 */

} __attribute__((aligned(32)));


/* OHCI CONTROL AND STATUS REGISTER MASKS */

/*
 * HcControl (control) register masks
 */
#define OHCI_CTRL_CBSR (3 << 0)  /* control/bulk service ratio */
#define OHCI_CTRL_PLE  (1 << 2)  /* periodic list enable */
#define OHCI_CTRL_IE   (1 << 3)  /* isochronous enable */
#define OHCI_CTRL_CLE  (1 << 4)  /* control list enable */
#define OHCI_CTRL_BLE  (1 << 5)  /* bulk list enable */
#define OHCI_CTRL_HCFS (3 << 6)  /* host controller functional state */
#define OHCI_CTRL_IR   (1 << 8)  /* interrupt routing */
#define OHCI_CTRL_RWC  (1 << 9)  /* remote wakeup connected */
#define OHCI_CTRL_RWE  (1 << 10) /* remote wakeup enable */

/* pre-shifted values for HCFS */
#define OHCI_USB_RESET   (0 << 6)
#define OHCI_USB_RESUME  (1 << 6)
#define OHCI_USB_OPER    (2 << 6)
#define OHCI_USB_SUSPEND (3 << 6)

/*
 * HcCommandStatus (cmdstatus) register masks
 */
#define OHCI_HCR (1 << 0)  /* host controller reset */
#define OHCI_CLF (1 << 1)  /* control list filled */
#define OHCI_BLF (1 << 2)  /* bulk list filled */
#define OHCI_OCR (1 << 3)  /* ownership change request */
#define OHCI_SOC (3 << 16) /* scheduling overrun count */

/*
 * masks used with interrupt registers:
 * HcInterruptStatus (intrstatus)
 * HcInterruptEnable (intrenable)
 * HcInterruptDisable (intrdisable)
 */
#define OHCI_INTR_SO   (1 << 0)  /* scheduling overrun */
#define OHCI_INTR_WDH  (1 << 1)  /* writeback of done_head */
#define OHCI_INTR_SF   (1 << 2)  /* start frame */
#define OHCI_INTR_RD   (1 << 3)  /* resume detect */
#define OHCI_INTR_UE   (1 << 4)  /* unrecoverable error */
#define OHCI_INTR_FNO  (1 << 5)  /* frame number overflow */
#define OHCI_INTR_RHSC (1 << 6)  /* root hub status change */
#define OHCI_INTR_OC   (1 << 30) /* ownership change */
#define OHCI_INTR_MIE  (1 << 31) /* master interrupt enable */


/* OHCI ROOT HUB REGISTER MASKS */

/* roothub.portstatus [i] bits */
#define RH_PS_CCS  0x00000001 /* current connect status */
#define RH_PS_PES  0x00000002 /* port enable status*/
#define RH_PS_PSS  0x00000004 /* port suspend status */
#define RH_PS_POCI 0x00000008 /* port over current indicator */
#define RH_PS_PRS  0x00000010 /* port reset status */
#define RH_PS_PPS  0x00000100 /* port power status */
#define RH_PS_LSDA 0x00000200 /* low speed device attached */
#define RH_PS_CSC  0x00010000 /* connect status change */
#define RH_PS_PESC 0x00020000 /* port enable status change */
#define RH_PS_PSSC 0x00040000 /* port suspend status change */
#define RH_PS_OCIC 0x00080000 /* over current indicator change */
#define RH_PS_PRSC 0x00100000 /* port reset status change */

/* What changed since it was cleared */
#define RH_PS_CHANGES (RH_PS_CSC | RH_PS_PESC | RH_PS_PSSC | RH_PS_OCIC | RH_PS_PRSC)

/* roothub.status bits */
#define RH_HS_LPS  0x00000001 /* local power status */
#define RH_HS_OCI  0x00000002 /* over current indicator */
#define RH_HS_DRWE 0x00008000 /* device remote wakeup enable */
#define RH_HS_LPSC 0x00010000 /* local power status change */
#define RH_HS_OCIC 0x00020000 /* over current indicator change */
#define RH_HS_CRWE 0x80000000 /* clear remote wakeup enable */

#define RH_HS_CHANGES (RH_HS_LPSC | RH_HS_OCIC)

/* roothub.b masks */
#define RH_B_DR   0x0000ffff /* device removable flags */
#define RH_B_PPCM 0xffff0000 /* port power control mask */

/* roothub.a masks */
#define RH_A_NDP    (0xff << 0)  /* number of downstream ports */
#define RH_A_PSM    (1 << 8)     /* power switching mode */
#define RH_A_NPS    (1 << 9)     /* no power switching */
#define RH_A_DT     (1 << 10)    /* device type (mbz) */
#define RH_A_OCPM   (1 << 11)    /* over current protection mode */
#define RH_A_NOCP   (1 << 12)    /* no over current protection */
#define RH_A_POTPGT (0xff << 24) /* power on to power good time */


/* hcd-private per-urb state */
struct urb_priv {
    struct ed* ed;
    bool       is_cancelled;
    uint16_t   length; /* Number of TDs in this request */
    uint16_t   td_cnt; /* The ones that are already done */
    struct td* td[];   /* All of them */
};

#define TD_HASH_SIZE 64


/* I/O memory used to communicate with the HC */
#define OHCI_REGS ((struct ohci_regs*)0xfed00000)

/* What every register is if the controller is gone */
#define NO_ANSWER 0xffffffff

/* Reading any register makes sure that the controller got everything written before */
static inline void flush_writes(void) {
    (void)readl(&OHCI_REGS->control);
}

/* The control and the bulk endpoints each have a list, that the controller goes through all the time */
struct ed_list {
    struct ed* last;    /* NULL if it's empty */
    uint32_t*  head;    /* Its register for the first one */
    uint32_t*  current; /* and for the one it's at */
    uint32_t   enable;  /* Its bit in the control register */
    uint32_t   filled;  /* and in the command register, for when there's something new */
};

/* The state of the controller, usb_hcd has the rest */
struct ohci {

    /*
     * main memory used to communicate with the HC (dma-consistent).
     * hcd adds to schedule for a live hc any time, but removals finish
     * only at the start of the next frame.
     */
    struct ohci_hcca* hcca;

    struct ed*        ed_rm_list; /* to be removed */

    struct ed_list    control_list;
    struct ed_list    bulk_list;
    struct ed*        periodic[NUM_INTS]; /* shadow int_table */

    /*
     * memory management for queue data structures
     */
    struct td*        td_hash[TD_HASH_SIZE];

    /*
     * driver state
     */
    bool              disabled;       /* e.g. got a UE, we're hung */
    int               load[NUM_INTS]; /* Reserved microseconds of each frame */
    uint32_t          hc_control;     /* copy of hc control reg */
};

extern struct ohci ohci;


/* ohci-hub.c */
extern uint32_t    roothub_a(void);
extern uint32_t    roothub_b(void);
extern uint32_t    roothub_status(void);
extern uint32_t    roothub_portstatus(int port);

/* ohci-mem.c */
extern struct td*  td_alloc(void);
extern void        td_free(struct td* td);
extern void        td_remember(struct td* td);
extern struct td*  dma_to_td(uint32_t td_dma);
extern struct ed*  ed_alloc(void);
extern void        ed_free(struct ed* ed);

/* ohci-q.c */
extern void        urb_free_priv(struct urb_priv* urb_priv);
extern void        finish_urb(struct urb* urb);
extern struct ed*  ed_get(struct usb_device* dev, uint32_t pipe, int interval);
extern int         ed_schedule(struct ed* ed);
extern void        start_urb_unlink(struct ed* ed);
extern void        td_submit_urb(struct urb* urb);
extern void        handle_done_list(void);

/* ohci-dbg.c */
#ifdef SPITRACE
extern const char* hcfs2string(uint32_t state);
extern void        ohci_dump(void);
extern void        ohci_dump_port(const char* label, int port, uint32_t status);
#else
static inline void ohci_dump(void) {}
static inline void ohci_dump_port(const char* label, int port, uint32_t status) {}
#endif

#endif /* USB_HOST_OHCI_H_ */
