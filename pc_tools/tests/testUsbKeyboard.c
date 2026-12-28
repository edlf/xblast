#include "drivers/usb/core/usb.h"
#include "tests.h"

static unsigned int now; // In milliseconds

static unsigned int getTime(void) {
    return now;
}

static unsigned int getTimeSince(unsigned int start) {
    return now - start;
}

static int submit(struct urb *urb) {
    return 0;
}

#define getMS               getTime
#define getElapsedTimeSince getTimeSince
#define usb_submit_urb      submit
#define usb_submit_int_urb  submit
#include "drivers/usb/sys/usbkey.c"

#define LEFT_SHIFT  0x02
#define RIGHT_SHIFT 0x20
#define LEFT_CTRL   0x01

static struct usb_kbd_info keyboard;

static void                sendReport(unsigned char modifiers, unsigned char key) {
    struct urb urb = {0};

    memset(keyboard.buffer, 0, sizeof(keyboard.buffer));
    keyboard.buffer[0] = modifiers;
    keyboard.buffer[2] = key;
    urb.context        = &keyboard;
    urb.actual_length  = KBD_REPORT_LENGTH;
    usb_kbd_irq(&urb);
}

static char type(unsigned char modifiers, unsigned char key) {
    sendReport(modifiers, key);
    sendReport(0, 0);
    return UsbKeyBoardGetCharacter();
}

// Usages from first to last give these characters
static bool types(unsigned char modifiers, unsigned char first, const char *characters) {
    for (int i = 0; characters[i] != '\0'; i++) {
        if (type(modifiers, first + i) != characters[i]) {
            print("  usage %02X\n", first + i);
            return false;
        }
    }
    return true;
}

// The usages are from the USB HID Usage Tables, section 10
void testUsbKeyboard(void) {
    startTest("USB keyboard: characters");
    CHECK(types(0, 0x04, "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b"));
    CHECK(types(LEFT_SHIFT, 0x04, "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b"));
    CHECK(types(RIGHT_SHIFT, 0x04, "ABC"));
    CHECK(types(LEFT_CTRL, 0x04, "abc"));
    CHECK(types(0, 0x2C, " -=[]\\\\;'`,./"));
    CHECK(types(LEFT_SHIFT, 0x2C, " _+{}||:\"~<>?"));
    CHECK(types(0, 0x54, "/*-+\n1234567890."));

    startTest("USB keyboard: the other keys are left for the menus");
    for (int key = 0x39; key < 0x54; key++) { // Caps lock, F1 to F12, arrows...
        CHECK(type(0, key) == 0 && UsbKeyBoardPeekKey() == key);
    }
    CHECK(type(0, 0x2B) == 0 && UsbKeyBoardPeekKey() == 0x2B); // Tab
    CHECK(type(0, 0x64) == 0 && type(0, 0xFF) == 0);

    startTest("USB keyboard: a key is only typed once, and not too late");
    sendReport(0, 0x04);
    CHECK(UsbKeyBoardGetCharacter() == 'a' && UsbKeyBoardGetCharacter() == 0 && UsbKeyBoardPeekKey() == 0);
    sendReport(0, 0x04); // Still held
    CHECK(UsbKeyBoardGetCharacter() == 0);
    sendReport(0, 0);
    sendReport(LEFT_SHIFT, 0x05);
    sendReport(0, 0x05); // Shift was released first
    CHECK(UsbKeyBoardGetCharacter() == 'B');
    sendReport(0, 0);
    sendReport(0, 0x06);
    now += KBD_EVENT_LIFETIME_MS + 1;
    CHECK(UsbKeyBoardGetCharacter() == 0);
}
