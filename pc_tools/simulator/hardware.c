// SPDX-License-Identifier: GPL-2.0-or-later

// The hardware of the Xbox and of the modchips, as far as XBlast OS needs it to show its menus. Everything above it is
// the real firmware, see boot/BootResetAction.c for how it starts.

#include "BiosIdentifier.h"
#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootVideo.h"
#include "FlashLowLevel.h"
#include "Heap.h"
#include "MenuActions.h"
#include "ModchipRegisters.h"
#include "OSImage.h"
#include "PciSetup.h"
#include "RamTestMenuActions.h"
#include "boot.h"
#include "config.h"
#include "drivers/ethernet/forcedeth.h"
#include "drivers/usb/sys/BootUSB.h"
#include "drivers/usb/sys/usbstorage.h"
#include "drivers/usb/sys/xpad.h"
#include "drivers/usb/sys/xremote.h"
#include "gpu.h"
#include "i2c.h"
#include "i2cRegisters.h"
#include "lib/misc/print.h"
#include "lib/time/timeManagement.h"
#include "pc_tools/tests/fakeDrive.h"
#include "pc_tools/tests/fakeLcd.h"
#include "pc_tools/tests/host.h"
#include "pci.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/settings/xblastSettings.h"
#include <stdarg.h>
#include <stdlib.h>

// The keyboard driver, to give it the keys of the window
#include "drivers/usb/sys/usbkey.c"

// The flash chips of the tests. Their ports are below, together with the ones of the other modchips.
uint32_t fakeTime;
#define ReadFromIO   readUserBankModchip
#define WriteToIO    writeUserBankModchip
#define switchOSBank setFlashBank
#include "pc_tools/tests/fakeFlash.c"
#undef ReadFromIO
#undef WriteToIO
#undef switchOSBank

#define DRIVE_SECTORS 39070080 // 20GB

#define WORK_TIME_MS          5
#define FLASH_STEPS_PER_PAUSE 500

// XBlast OS is in the second 256KB user bank
#define XENIUM_USER_BANK 4
#define MODXO_USER_BANK  5
#define MODXO_FLASH_SIZE (4 * 1024 * 1024)

// ---- What the fakes of the tests use ----

void check(bool success, const char* what, const char* file, int line) {
    char text[300];

    if (success == false) {
        sprintf(text, "The hardware doesn't expect this: %.100s in %.100s:%d\n", what, file, line);
        hostPrint(text);
    }
}

// ---- Saved on the PC ----

static uint8_t     savedEEPROM[256];

static const char* getFlashName(void) {
    switch (shared->modchip) {
    case MODCHIP_ID_XENIUM:
        return "flash-xenium.bin";
    case MODCHIP_ID_MODXO:
        return "flash-modxo.bin";
    case MODCHIP_ID_V1:
    case MODCHIP_ID_V1_PRE_EDITION:
    case MODCHIP_ID_XT:
        return "flash-xblast.bin";
    default:
        return "flash.bin";
    }
}

// They are encrypted with another key on each revision
static const char* getEEPROMName(void) {
    switch (shared->revision) {
    case XboxMotherboardRevision_1_0:
        return "eeprom-1.0.bin";
    case XboxMotherboardRevision_1_6:
        return "eeprom-1.6.bin";
    default:
        return "eeprom-1.1.bin"; // Up to 1.5
    }
}

static void endSimulator(int code) {
    pcSave(getFlashName(), flashMemory, flash.size);
    pcSave(getEEPROMName(), savedEEPROM, sizeof(savedEEPROM));
    pcExit(code);
}

// ---- Devices on the I2C bus ----

#define X3_EEPROM_ADDRESS 0x51

#define FAKE_BOARD_TEMP 38 // In degrees
#define FAKE_CPU_TEMP   45

static struct {
    uint16_t status;
    uint8_t  address, reg, control;
    uint8_t  data[4];
    int      position; // In data
} i2c;

static uint8_t     smcRegisters[256];
static uint8_t     encoderRegisters[256];
static int         versionPosition;

static const char* getSmcVersion(void) {
    switch (shared->revision) {
    case XboxMotherboardRevision_1_0:
        return "P01";
    case XboxMotherboardRevision_1_1:
        return "P05";
    case XboxMotherboardRevision_1_6:
        return "P2L";
    default:
        return "P11"; // From 1.2 to 1.5
    }
}

static uint8_t getEncoderAddress(void) {
    switch (shared->revision) {
    case XboxMotherboardRevision_1_6:
        return XCALIBUR_ADDRESS;
    case XboxMotherboardRevision_1_4:
        return FOCUS_ADDRESS;
    default:
        return CONEXANT_ADDRESS;
    }
}

static void writeSmc(uint8_t reg, uint8_t value) {
    smcRegisters[reg] = value;
    switch (reg) {
    case SMC_REG_VERSION:
        versionPosition = value;
        break;
    case SMC_REG_FAN_SPEED:
        smcRegisters[SMC_REG_FAN_READBACK] = value;
        break;
    case SMC_REG_LED_SEQUENCE:
        shared->ledSequence = value;
        break;
    case SMC_REG_POWER:
        if (value == SMC_POWER_OFF) {
            hostPrint("The Xbox is turned off.\n");
            endSimulator(EXIT_POWER_OFF);
        }
        hostPrint("The Xbox starts again. There is no other BIOS here, so it's XBlast OS each time.\n");
        endSimulator(EXIT_RESET);
        break;
    }
}

static uint8_t readSmc(uint8_t reg) {
    return reg == SMC_REG_VERSION ? getSmcVersion()[versionPosition++ % 3] : smcRegisters[reg];
}

// The registers of a device that only has memory. NULL if there's none.
static uint8_t* findRegisters(uint8_t address) {
    static uint8_t x3Registers[256];

    if (address == EEPROM_ADDRESS) {
        return savedEEPROM;
    }
    if (address == getEncoderAddress()) {
        return encoderRegisters;
    }
    if (address == X3_EEPROM_ADDRESS && shared->modchip == MODCHIP_ID_X3) {
        return x3Registers;
    }
    return NULL;
}

// Returns false if nothing answers
static bool runI2C(void) {
    const uint8_t address = i2c.address >> 1;
    const bool    isRead  = i2c.address & I2C_ADDRESS_READ;
    const int     type    = i2c.control & 0x07;
    const int     size    = type == I2C_CONTROL_BLOCK ? 4 : type == I2C_CONTROL_WORD ? 2
                                                                                     : 1;
    uint8_t*      registers;

    i2c.position = 0;
    if (address == SMC_ADDRESS) {
        if (isRead) {
            i2c.data[0] = readSmc(i2c.reg);
        } else {
            writeSmc(i2c.reg, i2c.data[0]);
        }
        return true;
    }
    if (address == TEMP_SENSOR_ADDRESS && shared->revision != XboxMotherboardRevision_1_6) {
        i2c.data[0] = FAKE_CPU_TEMP;
        return true;
    }
    if (address == XCALIBUR_ADDRESS && address == getEncoderAddress() && i2c.reg == 0xC1 && isRead) {
        i2c.data[0] = 0; // In 1/256 degrees
        i2c.data[1] = FAKE_CPU_TEMP;
        return true;
    }

    registers = findRegisters(address);
    if (registers == NULL) {
        return false;
    }
    for (int i = 0; i < size; i++) {
        uint8_t* const value = &registers[(i2c.reg + i) & 0xFF];

        if (isRead) {
            i2c.data[i] = *value;
        } else {
            *value = i2c.data[i];
        }
    }
    return true;
}

static uint8_t readI2C(uint16_t port) {
    switch (port) {
    case I2C_STATUS:
        return i2c.status;
    case I2C_DATA:
        return (i2c.control & 0x07) == I2C_CONTROL_BLOCK ? 4 : i2c.data[0];
    case I2C_BLOCK_DATA:
        return i2c.data[i2c.position++ & 3];
    }
    return 0;
}

static void writeI2C(uint16_t port, uint8_t value) {
    switch (port) {
    case I2C_CONTROL:
        i2c.control = value;
        i2c.status |= runI2C() ? I2C_STATUS_DONE : I2C_STATUS_ERROR;
        break;
    case I2C_ADDRESS:
        i2c.address  = value;
        i2c.position = 0;
        break;
    case I2C_REGISTER:
        i2c.reg = value;
        break;
    case I2C_BLOCK_DATA:
        i2c.data[i2c.position++ & 3] = value;
        break;
    }
}

// ---- Modchips ----

static uint8_t  xblastIO;     // The pins of the modchip
static uint32_t lcdWriteTime; // In ms, the last one

static bool     isXBlastModchip(void) {
    return shared->modchip == MODCHIP_ID_V1 || shared->modchip == MODCHIP_ID_V1_PRE_EDITION || shared->modchip == MODCHIP_ID_XT;
}

static uint8_t readModchip(uint16_t port) {
    if (flash.isXenium || flash.isModxo) {
        return readUserBankModchip(port);
    }
    if (port == MODCHIP_ID_REG && shared->modchip != MODCHIP_ID_X3 && shared->modchip != MODCHIP_ID_UNKNOWN) {
        return shared->modchip;
    }
    if (port == XBLAST_IO && isXBlastModchip()) {
        return xblastIO;
    }
    return 0xFF;
}

static void writeLCD(uint16_t port, uint8_t value) {
    fakeLcdTime  = pcGetTime();
    lcdWriteTime = getMS();
    fakeLcdWrite(port, value);
}

static void writeModchip(uint16_t port, uint8_t value) {
    if (shared->modchip == MODCHIP_ID_XENIUM) {
        if (port == XENIUM_LED || port == XENIUM_CONTROL) {
            writeUserBankModchip(port, value);
        }
        return;
    }
    if (shared->modchip == MODCHIP_ID_MODXO) {
        if (port >= MODXO_BANK && port <= MODXO_WRITE) {
            writeUserBankModchip(port, value);
        } else if (port == MODXO_LCD_COMMAND || port == MODXO_LCD_DATA) {
            writeLCD(port, value);
        }
        return;
    }
    if (port == LCD_DATA || port == X3_DISP_O_DAT || port == X3_DISP_O_CMD) {
        writeLCD(port, value);
    }
    if (isXBlastModchip() == false) {
        return;
    }
    if (port == XBLAST_IO) {
        xblastIO = value;
    } else if (port == XBLAST_CONTROL) {
        bankStart = value == BNK512 ? BANK512_START : value == BNK256 ? BANK256_START
                                                                      : BANKOS_START;
    }
}

// The end of an XBlast OS image, or the settings couldn't be saved. The rest isn't needed, it's not started from there.
static void addBiosIdentifier(void) {
    const struct BiosIdentifier id    = {.HeaderVersion = CurrentHeaderVersion, .Option1 = Option1_SaveSettingsLocationBit, .Name = PROG_NAME};
    uint8_t*                    saved = &flashMemory[getAddress(OS_IMAGE_SIZE - sizeof(id))];

    if (saved[0] == 0xFF) { // Not on a chip that was used before
        memcpy(saved, &id, sizeof(id));
    }
}

static void initFlash(void) {
    if (shared->modchip == MODCHIP_ID_XENIUM) {
        resetXeniumFlash(XENIUM_USER_BANK);
    } else if (shared->modchip == MODCHIP_ID_MODXO) {
        resetModxoFlash(MODXO_USER_BANK, MODXO_FLASH_SIZE);
    } else {
        resetFlash();
    }
    if (flash.isXenium == false && flash.isModxo == false && isXBlastModchip() == false) {
        flash.sectorSize       = 64 * 1024; // Another chip, or it would look like the one of an XBlast
        // Without a modchip, a 1.6 only has a ROM
        flash.isWriteProtected = shared->modchip == MODCHIP_ID_UNKNOWN && shared->revision == XboxMotherboardRevision_1_6;
    }
    if (isXBlastModchip()) {
        bankStart = BANKOS_START;
    }
    memset(flashMemory, 0xFF, sizeof(flashMemory));
    if (flash.isModxo) {
        memset(flashMemory, 0, 256 * 1024); // Its firmware
    }
    pcLoad(getFlashName(), flashMemory, flash.size);
    if (shared->isXBE == false) {
        addBiosIdentifier();
    }
}

// ---- I/O ports ----

#define PCI_ADDRESS_PORT 0xCF8
#define PCI_DATA_PORT    0xCFC

static uint32_t pciAddress;
static uint8_t  pciRegisters[2][32][256];

static uint8_t* getPciRegister(uint16_t port) {
    return &pciRegisters[(pciAddress >> 16) & 1][(pciAddress >> 11) & 31][(pciAddress & 0xFC) + port - PCI_DATA_PORT];
}

static bool isPciPort(uint16_t port) {
    return port >= PCI_DATA_PORT && port < PCI_DATA_PORT + 4;
}

static bool isDrivePort(uint16_t port) {
    return (port >= 0x1F0 && port <= 0x1F7) || port == 0x3F6 || (port >= 0xFF60 && port <= 0xFF67);
}

static bool isI2CPort(uint16_t port) {
    return port >= I2C_IO_BASE && port < I2C_IO_BASE + 16;
}

uint8_t inputByte(uint16_t port) {
    if (isDrivePort(port)) {
        return fakeInputByte(port);
    }
    if (isI2CPort(port)) {
        return readI2C(port);
    }
    return isPciPort(port) ? *getPciRegister(port) : readModchip(port);
}

uint16_t inputWord(uint16_t port) {
    if (isDrivePort(port)) {
        return fakeInputWord(port);
    }
    if (port == I2C_STATUS) {
        return i2c.status;
    }
    return port == I2C_DATA ? i2c.data[0] | i2c.data[1] << 8 : 0xFFFF;
}

uint32_t inputDword(uint16_t port) {
    if (port == TIMER_PORT) {
        return pcGetTime() * TIMER_TICKS_PER_MS / 1000;
    }
    return port == PCI_DATA_PORT ? *(uint32_t*)getPciRegister(port) : 0xFFFFFFFF;
}

void outputByte(uint16_t port, uint8_t value) {
    if (isDrivePort(port)) {
        fakeOutputByte(port, value);
    } else if (isI2CPort(port)) {
        writeI2C(port, value);
    } else if (isPciPort(port)) {
        *getPciRegister(port) = value;
        for (int i = 0; i < 2; i++) {
            udmaTimings[i] = pciRegisters[BUS_0][DEV_IDE][IDE_UDMA_TIMING + 3 - i];
        }
    } else {
        writeModchip(port, value);
    }
}

void outputWord(uint16_t port, uint16_t value) {
    if (isDrivePort(port)) {
        fakeOutputWord(port, value);
    } else if (port == I2C_STATUS) {
        i2c.status &= ~value;
    } else if (port == I2C_DATA && i2c.position == 0) { // Otherwise it's the size of a block
        i2c.data[0] = value;
        i2c.data[1] = value >> 8;
    }
}

void outputDword(uint16_t port, uint32_t value) {
    if (isDrivePort(port)) {
        fakeOutputDword(port, value);
    } else if (port == PCI_ADDRESS_PORT) {
        pciAddress = value;
    } else if (port == PCI_DATA_PORT) {
        *(uint32_t*)getPciRegister(port) = value;
    }
}

// ---- CPU, interrupts and RAM ----

volatile TRAY_STATE trayState;
volatile bool       isPowerButtonPressed;
volatile bool       isHardwareReady;

void                BootInterruptsWriteIdt(void) {
}

void BootPciPeripheralInitialization(void) {
}

void BootAGPBUSInitialization(void) {
}

void BootDetectMemorySize(void) {
    xbox_ram = shared->ramSize;
}

void initHeap(void) { // malloc() is the one of the PC, that finds mistakes
}

void cache_disable(void) {
}

void cache_enable(void) {
}

void loadMicrocodeUpdate(void) {
}

void cpuid(int op, uint32_t* eax, uint32_t* ebx, uint32_t* ecx, uint32_t* edx) {
    *eax = op == 1 ? 0x68A : 0;
    *ebx = *ecx = *edx = 0;
}

uint32_t getCPUFreq(void) {
    return 733;
}

uint32_t getCPUPlatformMask(void) {
    return 0;
}

uint32_t getMicrocodeRevision(void) {
    return 0;
}

static void showNoRamTest(void) {
    UiHeader("RAM test");
    printk("\nThere's no RAM to test in the simulator.");
    UIFooter();
}

void showMemTest(void* ignored) {
    showNoRamTest();
}

void showMemTest256(void* ignored) {
    showNoRamTest();
}

void showFullRamTest(void* ignored) {
    showNoRamTest();
}

// ---- USB: only the keyboard ----

struct xpad_data XPAD_current; // No controller

uint16_t         current_remote_key; // No DVD remote either
bool             remotekeyIsRepeat;
uint32_t         remoteKeyTime;

void             BootStartUSB(void) {
}

void BootStopUSB(void) {
}

bool UsbStorageIsAttached(uint32_t drive) {
    return false;
}

const char* UsbStorageGetName(uint32_t drive) {
    return "";
}

static void readKeys(void) {
    static struct usb_kbd_info keyboard;
    static uint32_t            readCount;

    while (readCount != shared->reportCount) {
        memcpy(keyboard.buffer, shared->reports[readCount % REPORT_COUNT], 8);
        usb_kbd_process_report(&keyboard, 8);
        readCount++;
    }
}

static void showLCD(void) {
    if (xLCD.enable == 0) {
        shared->lcdLines = 0;
        return;
    }
    for (int i = 0; i < xLCD.nbLines; i++) {
        for (int j = 0; j < xLCD.LineSize; j++) {
            shared->lcd[i][j] = fakeLcd.memory[(xLCD.LineStart[i] + j) % sizeof(fakeLcd.memory)];
        }
    }
    shared->lcdLength = xLCD.LineSize;
    shared->lcdLines  = xLCD.nbLines;
}

// So that the PC has time for other things. Not each time while the main loop has work, it only does one step of it each
// time: the LCD would be too slow. Flashing still gets some, or it would be over before the progress bar can be seen.
static void pauseIfPossible(void) {
    static uint32_t lastReadCount, flashTime, flashSteps;

    if (flashReadCount != lastReadCount) {
        lastReadCount = flashReadCount;
        flashTime     = getMS();
        flashSteps++;
    }
    if (getElapsedTimeSince(flashTime) < WORK_TIME_MS) {
        if (flashSteps % FLASH_STEPS_PER_PAUSE == 0) {
            pcSleep();
        }
    } else if (getElapsedTimeSince(lcdWriteTime) >= WORK_TIME_MS) {
        pcSleep();
    }
}

// Everything that waits calls this, so it's also where the window is updated
void USBPoll(void) {
    readKeys();
    showLCD();
    shared->width         = vmode.width;
    shared->height        = vmode.height;
    shared->isScreenSaver = gpuRead(PCRTC_START) == SCREEN_SAVER_START;
    if (shared->isClosing) {
        endSimulator(EXIT_POWER_OFF);
    }
    pauseIfPossible();
}

// ---- Network: a card without a cable ----

char          forcedeth_hw_addr[6];

EthernetStart eth_start(void) {
    memcpy(forcedeth_hw_addr, eeprom.MACAddress, sizeof(forcedeth_hw_addr));
    return EthernetStart_Done;
}

bool eth_has_link(void) {
    return false;
}

void eth_stop(void) {
}

int eth_poll_into(char* buffer, int* length) {
    return 0;
}

void eth_transmit(const char* destination, uint32_t type, uint32_t size, const void* data) {
}

// ---- Hard drive ----

static void writeSampleScripts(FATXPartition* partition, int folder) {
    static const char* const names[] = {"demo.script", "spi.script", "spi_demo.script", "test.script", "test2.script", "test3.script"};
    static uint8_t           data[64 * 1024];
    char                     path[60];

    for (int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        sprintf(path, "docs/example_scripts/%s", names[i]);
        const uint32_t size = pcReadSource(path, data, sizeof(data));
        if (size > 0) {
            FATXWriteFile(partition, folder, names[i], data, size);
        }
    }
}

// Not a real one, but it can be flashed
static void writeSampleBIOS(FATXPartition* partition, int folder, const char* name, uint32_t size) {
    uint8_t* const data = malloc(size);

    for (uint32_t i = 0; i < size; i++) {
        data[i] = i * 13 + (i >> 9);
    }
    data[0] = 0x09; // Start of a real BIOS
    data[3] = 0xFF;
    FATXWriteFile(partition, folder, name, data, size);
    free(data);
}

static void writeSampleFiles(void) {
    FATXPartition* partition = FATXOpenDrive(0, 'C');
    int            folder;

    folder = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");
    writeSampleScripts(partition, FATXMakeDir(partition, folder, "scripts"));
    CloseFATXPartition(partition);

    partition = FATXOpenDrive(0, 'E');
    folder    = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "BIOS");
    writeSampleBIOS(partition, folder, "Sample 256KB.bin", 256 * 1024);
    writeSampleBIOS(partition, folder, "Sample 512KB.bin", 512 * 1024);
    writeSampleBIOS(partition, folder, "Sample 1MB.bin", 1024 * 1024);
    CloseFATXPartition(partition);
}

static void formatDrive(void) {
    populateSettingsStructWithDefault(&xblastSettings); // Or it would be slow, without UDMA
    BootIdeInit();
    FATXFormatDriveC(0, false);
    FATXFormatDriveE(0, false);
    FATXFormatCacheDrives(0, false);
    FATXSetBRFR(0);
    FATXFormatExtendedDrive(0, FATX_FIRST_EXTENDED_PARTITION, SECTOR_EXTEND, FATXGetUsableEnd(0) - SECTOR_EXTEND);
    writeSampleFiles();
}

static void initDrive(void) {
    uint16_t* const identify = drives[0].identify;
    bool            isNew;

    resetDrives();
    drives[0].isOnDisk = true;
    identify[60]       = DRIVE_SECTORS & 0xFFFF; // Twice, the second one is for 48 bits
    identify[61]       = DRIVE_SECTORS >> 16;
    identify[100]      = identify[60];
    identify[101]      = identify[61];

    isNew              = pcOpenDrive((uint64_t)DRIVE_SECTORS * 512);
    if (isNew && shared->isUnformatted == 0) {
        formatDrive();
    }
}

// ---- Start ----

static uint8_t getMCPXRevisionOf(uint32_t revision) {
    switch (revision) {
    case XboxMotherboardRevision_1_0:
        return 0xB2;
    case XboxMotherboardRevision_1_6:
        return 0xD5;
    default:
        return 0xD4;
    }
}

void runXBlastOS(void) {
    // Registers and values that are read or written at their real address
    pcMapMemory(GPU_BASE, 16 * 1024 * 1024);
    pcMapMemory(0xFEF00000, 4096); // Network card
    pcMapMemory(CODE_LOC_START, 4096);
    *(uint32_t*)(CODE_LOC_START + 0x20)               = shared->isXBE ? XBE : ROM;
    *(uint32_t*)(GPU_BASE + GPU_PMC)                  = shared->revision == XboxMotherboardRevision_1_6 ? 0xD3 : 0xA3;

    pciRegisters[BUS_0][DEV_ISA_BRIDGE][PCI_REVISION] = getMCPXRevisionOf(shared->revision);
    smcRegisters[SMC_REG_AV_PACK]                     = shared->avPack;
    smcRegisters[SMC_REG_BOARD_TEMP]                  = FAKE_BOARD_TEMP;
    smcRegisters[SMC_REG_FAN_READBACK]                = 10;

    identifyXboxHardware(); // Also done later, but the EEPROM depends on it
    if (pcLoad(getEEPROMName(), savedEEPROM, sizeof(savedEEPROM)) == false) {
        memcpy(savedEEPROM, getRecoveryImage(), sizeof(savedEEPROM));
    }
    initFlash();
    initDrive();
    shared->isNew = 0; // Not again after a reset

    BootResetAction();
}

#ifdef SPITRACE
// The messages of the developer version. They would go to the pins of the modchip.
void __wrap_printTextSPI(const char* functionName, const char* buffer, ...) {
    char    text[400];
    int     length = sprintf(text, "[%s] ", functionName);
    va_list args;

    if (buffer != NULL) {
        va_start(args, buffer);
        vsprintf(&text[length], buffer, args);
        va_end(args);
        hostPrint(text);
    }
}
#endif
