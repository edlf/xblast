// SPDX-License-Identifier: GPL-2.0-or-later

#include "BiosIdentifier.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "ioports.h"
#include "string.h"
#include "tests.h"
#include "xblast/modchip/ModchipBanks.h"

static uint8_t               readPort(uint16_t port);
static void                  writePort(uint16_t port, uint8_t value);
static int                   readX3(uint8_t address, uint8_t offset);
static bool                  readFlashID(void);
static struct BiosIdentifier readImageEnd(void);

// The makefile hides everything defined here from the other tests
#define IoInputByte(port)         readPort(port)
#define IoOutputByte(port, value) writePort(port, value)
#include "xblast/modchip/ModchipControl.c"
#define i2cReadByte(address, offset) readX3(address, offset)
#define Flash_ReadDeviceInfo         readFlashID
#define getBiosIdentifierFromFlash   readImageEnd
#include "xblast/HardwareIdentifier.c"

static struct {
    uint8_t id;
    uint8_t pins;
    int     x3Reply;
    bool    isStartedFromIt;
    bool    hasBanks;    // Its bank register works. Always true with a known ID.
    uint8_t bank;        // Last one that was selected
    char    writes[200]; // "port=value " for each one
} modchip;

static uint8_t readPort(uint16_t port) {
    if (port == MODXO_ID) {
        return 0xFF;
    }
    CHECK(port == MODCHIP_ID_REG || port == XBLAST_IO);
    return port == MODCHIP_ID_REG ? modchip.id : modchip.pins;
}

static void writePort(uint16_t port, uint8_t value) {
    if (port == XBLAST_IO) {
        modchip.pins = (value & 0xF1) | (modchip.pins & 0x0E); // The inputs and A19 can't be written
    }
    if (port == XBLAST_CONTROL && modchip.hasBanks) {
        modchip.bank = value;
    }
    sprintf(&modchip.writes[strlen(modchip.writes)], "%X=%X ", port, value);
}

static int readX3(uint8_t address, uint8_t offset) {
    CHECK(address == 0x51 && offset == 0);
    return modchip.x3Reply;
}

static bool readFlashID(void) {
    CHECK(modchipId == 0); // Otherwise it would select a bank
    flashDevice.type.manufacturerId = modchip.isStartedFromIt ? 0xBF : 0x01;
    flashDevice.type.deviceId       = modchip.isStartedFromIt ? 0x5B : 0xD5;
    return true;
}

// XBlast OS is only in its own bank
static struct BiosIdentifier readImageEnd(void) {
    struct BiosIdentifier id;

    memset(&id, modchip.bank, sizeof(id));
    if (modchip.bank == FlashBank_OSBank) {
        strcpy(id.Name, PROG_NAME);
    }
    return id;
}

static void start(uint8_t id, bool isStartedFromIt) {
    resetXbox(NO_MODCHIP, false);
    resetFlash();
    memset(&modchip, 0, sizeof(modchip));
    memset(&GenPurposeIOs, 0, sizeof(GenPurposeIOs));
    modchip.id              = id;
    modchip.x3Reply         = ERR_I2C_ERROR_BUS;
    modchip.pins            = 0xA2;
    modchip.isStartedFromIt = isStartedFromIt;
    modchip.bank            = FlashBank_OSBank;
    modchipId               = 0;
    TSOPRecoveryMode        = true;
    A19controlModBoot       = BNKFULLTSOP;
    setTSOPBootBank(FlashBank_NoBank);
    identifyModchipHardware();
}

static void testDetection(void) {
    static const struct {
        uint8_t     id;
        bool        isStartedFromIt;
        uint16_t    hardware;
        const char* writes;
        const char* name;
    } consoles[] = {
        {            MODCHIP_ID_V1,  true,      MODCHIP_ID_V1, "F70F=87 ",             "XBlast Lite V1"},
        {            MODCHIP_ID_V1, false, MODCHIP_ID_V1_TSOP,    "FF=0 ",        "Unsupported modchip"},
        {MODCHIP_ID_V1_PRE_EDITION,  true,      MODCHIP_ID_V1, "F70F=87 ", "XBlast Lite V1 Pre-Edition"},
        {MODCHIP_ID_V1_PRE_EDITION, false, MODCHIP_ID_V1_TSOP,    "FF=0 ",        "Unsupported modchip"},
        {            MODCHIP_ID_XT,  true,      MODCHIP_ID_XT, "F70F=87 ",             "Aladdin XBlast"},
        {            MODCHIP_ID_XT, false, MODCHIP_ID_XT_TSOP,    "FF=0 ",        "Unsupported modchip"},
        {           MODCHIP_ID_XX1, false,     MODCHIP_ID_XX1,         "",              "SmartXX V1/V2"},
        {           MODCHIP_ID_XX2, false,     MODCHIP_ID_XX2,         "",              "SmartXX V1/V2"},
        {         MODCHIP_ID_XXOPX, false,   MODCHIP_ID_XXOPX,         "",             "SmartXX LT OPX"},
        {           MODCHIP_ID_XX3, false,     MODCHIP_ID_XX3,         "",                 "SmartXX V3"},
        {                     0xFF, false,                  0,         "",        "Unsupported modchip"},
        {                     0xFF,  true,                  0,         "",        "Unsupported modchip"},
    };

    startTest("Modchip: detection");
    for (int i = 0; i < sizeof(consoles) / sizeof(consoles[0]); i++) {
        start(consoles[i].id, consoles[i].isStartedFromIt);
        CHECK(modchipId == consoles[i].hardware);
        CHECK(strcmp(modchip.writes, consoles[i].writes) == 0);
        CHECK(strcmp(getModchipName(), consoles[i].name) == 0);
        CHECK(isPreEdition() == (consoles[i].id == MODCHIP_ID_V1_PRE_EDITION));
        CHECK(currentFlashBank == FlashBank_OSBank && TSOPRecoveryMode == isXBlastCompatible());
        CHECK(GenPurposeIOs.A19BufEn == isPureXBlast()); // Only read from these
        CHECK(isLCDSupported() == (isPureXBlast() || strncmp(consoles[i].name, "SmartXX", 7) == 0));
        CHECK(isLCDContrastSupport() == (isLCDSupported() && consoles[i].id != MODCHIP_ID_XXOPX));
    }

    modchip.x3Reply = 0x12;
    identifyModchipHardware();
    CHECK(isXecuter3());
    modchipId       = 0;
    modchip.x3Reply = 0xFF;
    identifyModchipHardware();
    CHECK(modchipId == 0);
}

static void testChoices(void) {
    static const struct {
        uint8_t  id;
        bool     isStartedFromIt, hasBanks;
        uint8_t  choice;
        uint16_t hardware;
    } consoles[] = {
        // Nothing is known about these
        {                     0xFF, false, false,   ModchipChoice_Xecuter3,      MODCHIP_ID_X3},
        {                     0xFF, false, false,    ModchipChoice_SmartXX,     MODCHIP_ID_XX2},
        {                     0xFF, false, false, ModchipChoice_SmartXXOPX,   MODCHIP_ID_XXOPX},
        {                     0xFF, false, false,   ModchipChoice_SmartXX3,     MODCHIP_ID_XX3},
        {                     0xFF, false, false,      ModchipChoice_Other, MODCHIP_ID_UNKNOWN},
        {                     0xFF, false, false,     ModchipChoice_Xenium, MODCHIP_ID_UNKNOWN},
        {                     0xFF, false, false,      ModchipChoice_Modxo, MODCHIP_ID_UNKNOWN},
        {           MODCHIP_ID_XX1, false, false,   ModchipChoice_SmartXX3,     MODCHIP_ID_XX3},
        // Only if the banks can be selected
        {                     0xFF,  true,  true,     ModchipChoice_XBlast,      MODCHIP_ID_V1},
        {                     0xFF,  true,  true,    ModchipChoice_Aladdin,      MODCHIP_ID_XT},
        {                     0xFF,  true, false,     ModchipChoice_XBlast, MODCHIP_ID_UNKNOWN},
        {                     0xFF,  true, false,    ModchipChoice_Aladdin, MODCHIP_ID_UNKNOWN},
        {                     0xFF, false,  true,     ModchipChoice_XBlast, MODCHIP_ID_UNKNOWN},
        // These have the same banks
        {            MODCHIP_ID_V1,  true,  true,    ModchipChoice_Aladdin,      MODCHIP_ID_XT},
        {            MODCHIP_ID_XT,  true,  true,     ModchipChoice_XBlast,      MODCHIP_ID_V1},
        {            MODCHIP_ID_XT, false,  true,     ModchipChoice_XBlast, MODCHIP_ID_V1_TSOP},
        {MODCHIP_ID_V1_PRE_EDITION,  true,  true,     ModchipChoice_XBlast,      MODCHIP_ID_V1},
        // For sure
        {            MODCHIP_ID_V1,  true,  true,   ModchipChoice_Xecuter3,      MODCHIP_ID_V1},
        {            MODCHIP_ID_XT,  true,  true,      ModchipChoice_Other,      MODCHIP_ID_XT},
        {            MODCHIP_ID_V1,  true,  true,     ModchipChoice_Xenium,      MODCHIP_ID_V1},
    };

    startTest("Modchip: picked by the user");
    for (int i = 0; i < sizeof(consoles) / sizeof(consoles[0]); i++) {
        start(consoles[i].id, consoles[i].isStartedFromIt);
        modchip.hasBanks = consoles[i].hasBanks;
        CHECK(useModchipChoice(consoles[i].choice));
        if (modchipId != consoles[i].hardware) {
            print("  console %d is 0x%04X\n", i, modchipId);
            CHECK(false);
        }
        CHECK(modchip.bank == FlashBank_OSBank);
        CHECK(isPreEdition() == (consoles[i].id == MODCHIP_ID_V1_PRE_EDITION));
        CHECK(useModchipChoice(ModchipChoice_Auto)); // As before
    }

    // It isn't an Xecuter 3 if the user says so
    start(0xFF, false);
    modchip.x3Reply = 0x12;
    CHECK(useModchipChoice(ModchipChoice_Other) && isXecuter3() == false);
    CHECK(useModchipChoice(ModchipChoice_Auto) && isXecuter3());
}

static void testPins(void) {
    startTest("Modchip: pins");
    start(MODCHIP_ID_V1, true);
    modchip.pins = 0xAB; // GPO3, GPO1, GPI1, A19 and 5V
    readModchipPins();
    CHECK(GenPurposeIOs.GPO3 && GenPurposeIOs.GPO1 && GenPurposeIOs.GPI1 && GenPurposeIOs.A19BufEn && GenPurposeIOs.EN_5V);
    CHECK((GenPurposeIOs.GPO2 || GenPurposeIOs.GPO0 || GenPurposeIOs.GPI0) == false);

    // Only what's asked changes
    changeModchipPins(0x6, 0xC);
    CHECK(modchip.pins == 0xCB && GenPurposeIOs.GPO2 && GenPurposeIOs.GPO1 == false && GenPurposeIOs.GPI1);

    // This one doesn't know what changed since
    modchip.pins = 0x01;
    changeModchipPinsFast(0x1, 0x1);
    CHECK(modchip.pins == 0xD1);
    modchip.pins = 0x01;
    changeModchipPins(0x1, 0x1);
    CHECK(modchip.pins == 0x11);
}

static bool writes(const char* expected) {
    const bool result = strcmp(modchip.writes, expected) == 0;

    modchip.writes[0] = '\0';
    return result;
}

static void testBanks(void) {
    startTest("Modchip: banks");
    for (int bank = 0; bank < 256; bank++) {
        CHECK(isUserBank(bank) == false); // Only a Xenium and a Modxo have some
    }
    start(MODCHIP_ID_V1, true);
    modchip.writes[0] = '\0';
    switchOSBank(FlashBank_512Bank);
    driveTSOPBank(FlashBank_SplitTSOP0Bank); // Not from here
    CHECK(writes("F70F=84 "));
    A19controlModBoot = BNKTSOPSPLIT1;
    switchBootBank(FlashBank_256Bank);
    switchBootBank(FlashBank_SplitTSOP0Bank); // Has its own
    CHECK(writes("F70F=9E F70F=10 "));

    // Never one of the modchip, the TSOP would disappear while we use it
    start(MODCHIP_ID_V1, false);
    modchip.writes[0] = '\0';
    switchOSBank(FlashBank_512Bank);
    switchOSBank(FlashBank_OSBank);
    CHECK(writes(""));
    driveTSOPBank(FlashBank_SplitTSOP1Bank);
    setTSOPBootBank(FlashBank_SplitTSOP0Bank);
    switchOSBank(FlashBank_OSBank);
    CHECK(writes("F70F=18 F70F=10 "));

    start(0xFF, false);
    switchOSBank(FlashBank_512Bank);
    switchBootBank(FlashBank_512Bank);
    selectFlashBank(FlashBank_512Bank);
    CHECK(writes("") && currentFlashBank == FlashBank_OSBank);
}

void testModchip(void) {
    testDetection();
    testChoices();
    testPins();
    testBanks();
}
