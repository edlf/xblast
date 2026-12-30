// SPDX-License-Identifier: GPL-2.0-or-later

#include "EepromEditMenuActions.h"
#include "BootEEPROM.h"
#include "MenuActions.h"
#include "ToolsMenuActions.h"
#include "lib/cromwell/cromString.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/menu/misc/FileBrowser.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/modchip/xblastDebug.h"
#include <stdlib.h>

// Returns the new end
static char* appendBytes(char* end, const uint8_t* bytes, uint32_t size) {
    for (int i = 0; i < size; i++) {
        end += sprintf(end, " %02X", bytes[i]);
    }
    return end;
}

void displayEditEEPROMBuffer(void* ignored) {
    DecryptedEEPROM             decrypted;
    const EEPROM_EncryptVersion version = decryptEEPROMData(editeeprom, &decrypted);
    const uint8_t*              mac     = editeeprom->MACAddress;
    char                        serial[sizeof(editeeprom->SerialNumber) + 1];
    char                        text[512], *end = text;

    memcpy(serial, editeeprom->SerialNumber, sizeof(editeeprom->SerialNumber)); // Not terminated in the EEPROM
    serial[sizeof(editeeprom->SerialNumber)] = '\0';

    UiHeader("Modified EEPROM buffer content");
    end += sprintf(end, "\nEEPROM version: %u%s", version, version == EEPROM_EncryptInvalid ? " (corrupted!)" : "");

    end += sprintf(end, "\nDecrypted Confounder:");
    end = appendBytes(end, decrypted.confounder, sizeof(decrypted.confounder));
    end += sprintf(end, "\nDecrypted HDDKey:");
    end = appendBytes(end, decrypted.HDDKey, sizeof(decrypted.HDDKey));
    end += sprintf(end, "\nDecrypted GameRegion:");
    end = appendBytes(end, (const uint8_t*)&decrypted.gameRegion, sizeof(decrypted.gameRegion));
    end += sprintf(end, " (%s)", getGameRegionText(decrypted.gameRegion & 0xFF)); // Hopefully, everything we need is in first byte.

    end += sprintf(end, "\nMAC address: %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    end += sprintf(end, "\nSerial Number: %s", serial);
    end += sprintf(end, "\nOnline Key:");
    end = appendBytes(end, editeeprom->OnlineKey, sizeof(editeeprom->OnlineKey));

    printCenteredBlock(text);
    UIFooter();
}

void LastResortRecovery(void* ignored) {
    if (ConfirmDialog("Overwrite EEPROM with generic image?")) {
        UiHeader("Last resort recovery");
        loadEEPROMImage((const uint8_t*)getRecoveryImage(), sizeof(EEPROMDATA), true);
        UIFooter();
    }
}

// Tries every value of each byte in the encrypted part, one byte at a time. This only fixes an EEPROM with a single
// wrong byte there.
static bool bruteForceFixEEprom(void) {
    EEPROMDATA     attempt;
    uint8_t* const bytes = (uint8_t*)&attempt;

    memcpy(&attempt, editeeprom, sizeof(attempt));
    for (int position = 0; position < sizeof(DecryptedEEPROM); position++) {
        const uint8_t original = bytes[position];

        for (int value = 0; value <= 0xFF; value++) {
            bytes[position] = value;
            if (decryptEEPROMData(&attempt, NULL) != EEPROM_EncryptInvalid) {
                memcpy(editeeprom, &attempt, sizeof(attempt));
                return true;
            }
        }
        bytes[position] = original;
    }
    return false;
}

void bruteForceFixDisplayresult(void* ignored) {
    UiHeader("Brute Force Fix EEPROM");
    if (decryptEEPROMData(editeeprom, NULL) != EEPROM_EncryptInvalid) {
        printk("\n\nBrute force fix not useful here.\nAborting.\n\n\n");
    } else if (bruteForceFixEEprom()) {
        printk("\n\nSuccessfully fixed!\n\n\n");
    } else {
        printk("\n\nEEPROM could not be fixed...\nUse \"Last resort recovery\" feature or try something else.\n\n\n");
    }
    UIFooter();
}

void confirmSaveToEEPROMChip(void* ignored) {
    replaceEEPROMContentFromBuffer(editeeprom);
}

static void showNotChanged(const char* reason) {
    UiHeader("EEPROM buffer not changed");
    printk("\n%s", reason);
    UIFooter();
}

static void showWrongLength(uint32_t length, const char* characters) {
    char reason[50];

    sprintf(reason, "Exactly %u %s are needed.", length, characters);
    showNotChanged(reason);
}

static uint8_t hexDigitValue(char digit) {
    return digit <= '9' ? digit - '0' : digit - 'A' + 10;
}

// Returns false if nothing was changed
static bool editHexField(uint8_t* bytes, uint32_t size) {
    char text[KEYBOARD_MAX_LENGTH + 1];

    for (int i = 0; i < size; i++) {
        sprintf(&text[i * 2], "%02X", bytes[i]);
    }

    if (OnScreenKeyboard(text, size * 2, 3, HEX_KEYPAD) == false) {
        return false;
    }
    if (strlen(text) != size * 2) {
        showWrongLength(size * 2, "characters");
        return false;
    }

    for (int i = 0; i < size; i++) {
        bytes[i] = hexDigitValue(text[i * 2]) << 4 | hexDigitValue(text[i * 2 + 1]);
    }
    return true;
}

void editMACAddress(void* ignored) {
    if (editHexField(editeeprom->MACAddress, sizeof(editeeprom->MACAddress))) {
        updateFactoryChecksum(editeeprom);
    }
}

void editOnlineKey(void* ignored) {
    if (editHexField(editeeprom->OnlineKey, sizeof(editeeprom->OnlineKey))) {
        updateFactoryChecksum(editeeprom);
    }
}

void editSerialNumber(void* ignored) {
    const uint32_t length = sizeof(editeeprom->SerialNumber);
    char           text[sizeof(editeeprom->SerialNumber) + 1];

    memcpy(text, editeeprom->SerialNumber, length);
    text[length] = '\0';
    for (int i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') { // Corrupt, or never written
            text[0] = '\0';
            break;
        }
    }

    if (OnScreenKeyboard(text, length, 3, DIGIT_KEYPAD) == false) {
        return;
    }
    if (strlen(text) != length) {
        showWrongLength(length, "digits");
        return;
    }

    memcpy(editeeprom->SerialNumber, text, length); // Not terminated in the EEPROM
    updateFactoryChecksum(editeeprom);
}

void editHDDKey(void* ignored) {
    DecryptedEEPROM             decrypted;
    const EEPROM_EncryptVersion version = decryptEEPROMData(editeeprom, &decrypted);

    if (version == EEPROM_EncryptInvalid) {
        showNotChanged("It can't be decrypted. Restore or fix it first.");
        return;
    }

    // Connected drives are locked again with the new key when saving. Nothing can be done for the others.
    if (ConfirmDialog("Drives that aren't connected\n\2stay locked with the old key!")) {
        if (editHexField(decrypted.HDDKey, sizeof(decrypted.HDDKey))) {
            encryptEEPROMData(&decrypted, editeeprom, version);
        }
    }
}

static bool isEEPROMSize(const uint32_t size) {
    return size == sizeof(EEPROMDATA);
}

static void useEEPROMFile(uint8_t* buffer, const uint32_t size, const char* name) {
    UiHeader("Load EEPROM image from file");
    loadEEPROMImage(buffer, size, true);
    free(buffer);
    UIFooter();
}

void restoreEEPROMFromFile(void* unused) {
    static const FileBrowserType eepromBrowser = {
        .title          = "Restore EEPROM",
        .emptyText      = "No EEPROM files or folders.",
        .isMatchingSize = isEEPROMSize,
        .useFile        = useEEPROMFile,
    };

    browseDriveFiles(&eepromBrowser);
}

static EEPROM_EncryptVersion getConsoleVersion(void) {
    switch (getMotherboardRevision()) {
    case XboxMotherboardRevision_DEBUGKIT:
    case XboxMotherboardRevision_DEVKIT:
    case XboxMotherboardRevision_1_0:
        return EEPROM_EncryptV1_0;
    case XboxMotherboardRevision_1_1:
    case XboxMotherboardRevision_1_2:
    case XboxMotherboardRevision_1_4:
        return EEPROM_EncryptV1_1;
    case XboxMotherboardRevision_1_6:
        return EEPROM_EncryptV1_6;
    default:
        return EEPROM_EncryptInvalid;
    }
}

// Returns NULL if it worked, or the reason why it didn't
static const char* convertEEPROMImage(const uint8_t* image, uint32_t size) {
    const EEPROMDATA*           newEeprom      = (const EEPROMDATA*)image;
    const EEPROM_EncryptVersion consoleVersion = getConsoleVersion();
    EEPROM_EncryptVersion       imageVersion;
    DecryptedEEPROM             decrypted;

    if (image == NULL) {
        return "Unknown EEPROM error.";
    }
    if (size != sizeof(EEPROMDATA)) {
        return "EEPROM image file size wrong.";
    }

    imageVersion = EepromSanityCheck(newEeprom);
    debugSPIPrint(DEBUG_GENERAL_UI, "EEPROM image version : %u, console version : %u\n", imageVersion, consoleVersion);
    if (imageVersion == EEPROM_EncryptInvalid) {
        return "Invalid EEPROM image file.";
    }
    if (consoleVersion == EEPROM_EncryptInvalid) {
        return "Unknown EEPROM error.";
    }
    if (imageVersion != consoleVersion && ConfirmDialog("EEPROM versions mismatch!\n\2Continue anyway?") == false) {
        return "Aborted operation.";
    }

    memcpy(editeeprom, newEeprom, sizeof(EEPROMDATA));
    decryptEEPROMData(newEeprom, &decrypted);
    encryptEEPROMData(&decrypted, editeeprom, consoleVersion);

    // They can be wrong in the image
    updateFactoryChecksum(editeeprom);
    updateUserChecksum(editeeprom);
    return NULL;
}

bool loadEEPROMImage(const uint8_t* image, uint32_t size, bool verbose) {
    const char* problem = convertEEPROMImage(image, size);

    if (verbose) {
        if (problem == NULL) {
            printk("\n\nSuccess!.\nEEPROM image successfully loaded to modified EEPROM buffer.");
        } else {
            printk("\n\nError!\n%s", problem);
        }
    }
    return problem == NULL;
}
