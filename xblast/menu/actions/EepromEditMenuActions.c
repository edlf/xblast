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
#include <stddef.h>
#include <stdlib.h>

static bool bruteForceFixEEprom(void);

void        displayEditEEPROMBuffer(void* ignored) {
    int     i;
    uint8_t decryptedWholeBuffer[0x30];
    uint8_t version;
    char    serialString[13];
    char    text[512], *end = text;

    version = decryptEEPROMData((uint8_t*)editeeprom, decryptedWholeBuffer);
    UiHeader("Modified EEPROM buffer content");

    end += sprintf(end, "\nEEPROM version: %u", version);
    if (version < EEPROM_EncryptV1_0 || version > EEPROM_EncryptV1_6) {
        end += sprintf(end, " (corrupted!)");
    }

    end += sprintf(end, "\nDecrypted Confounder:");
    for (i = 0; i < 8; i++) {
        end += sprintf(end, " %02X", decryptedWholeBuffer[20 + i]);
    }
    end += sprintf(end, "\nDecrypted HDDKey:");
    for (i = 0; i < 16; i++) {
        end += sprintf(end, " %02X", decryptedWholeBuffer[28 + i]);
    }

    end += sprintf(end, "\nDecrypted GameRegion:");
    for (i = 0; i < 4; i++) {
        end += sprintf(end, " %02X", decryptedWholeBuffer[44 + i]);
    }

    end += sprintf(end, " (%s)", getGameRegionText((decryptedWholeBuffer[44] <= 4) ? decryptedWholeBuffer[44] : EEPROM_XBERegionInvalid)); // Hopefully, everything we need is in first byte.

    end += sprintf(end, "\nMAC address: %02X:%02X:%02X:%02X:%02X:%02X",
                          editeeprom->MACAddress[0], editeeprom->MACAddress[1], editeeprom->MACAddress[2],
                          editeeprom->MACAddress[3], editeeprom->MACAddress[4], editeeprom->MACAddress[5]);

    memcpy(serialString, editeeprom->SerialNumber, 12);
    serialString[12] = '\0';
    end += sprintf(end, "\nSerial Number: %s", serialString);

    end += sprintf(end, "\nOnline Key:");
    for (i = 0; i < 16; i++) {
        end += sprintf(end, " %02X", editeeprom->OnlineKey[i]);
    }

    printCenteredBlock(text);
    UIFooter();
}


void LastResortRecovery(void* ignored) {
    if (ConfirmDialog("Overwrite EEPROM with generic image?")) {
        const EEPROMDATA* data = getRecoveryImage();

        updateEEPROMEditBufferFromInputBuffer((uint8_t*)data, sizeof(EEPROMDATA), true);
    }
}

void bruteForceFixDisplayresult(void* ignored) {
    uint8_t eepromVersion;

    UiHeader("Brute Force Fix EEPROM");
    eepromVersion = decryptEEPROMData((uint8_t*)editeeprom, NULL);

    if (eepromVersion < EEPROM_EncryptV1_0 || eepromVersion > EEPROM_EncryptV1_6) {
        if (bruteForceFixEEprom()) {
            // success
            printk("\n\nSuccessfully fixed!\n\n\n");
        } else {
            printk("\n\nEEPROM could not be fixed...\nUse \"Last resort recovery\" feature or try something else.\n\n\n");
        }
    } else {
        printk("\n\nBrute force fix not useful here.\nAborting.\n\n\n");
    }
    UIFooter();
}

static bool bruteForceFixEEprom(void) {
    uint8_t  ver, bytepos;
    int      bytecombinations;
    uint8_t* teeprom;
    teeprom = malloc(sizeof(EEPROMDATA));

    // Fix attempt to sucessfully decrypt 48 first bytes of EEPROM by
    // trying to change a single byte in the buffer. all possible values
    // of this byte are tried in the calculation. If this yields no
    // positive result, next byte in buffer is given the same treatment.
    // So, effectively, this technique can only recover a corrupt
    // EEPROM with only a single corrupt byte in it's first 48 bytes.
    for (bytepos = 0; bytepos < 0x30; bytepos++) {
        for (bytecombinations = 0; bytecombinations < 0x100; bytecombinations++) {
            memcpy(teeprom, editeeprom, sizeof(EEPROMDATA));
            teeprom[bytepos] = bytecombinations;
            ver              = decryptEEPROMData(teeprom, NULL);
            if (ver >= EEPROM_EncryptV1_0 && ver <= EEPROM_EncryptV1_6) {
                memcpy(editeeprom, teeprom, sizeof(EEPROMDATA));
                free(teeprom);
                return true;
            }
        }
    }

    free(teeprom);
    return false; // No Match found
}

void confirmSaveToEEPROMChip(void* ignored) {
    if (replaceEEPROMContentFromBuffer(editeeprom)) {
        UiHeader("Operation aborted");
        printk("\nInvalid EEPROM image data.");
        printk("\nData not saved!");
        UIFooter();
    }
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

// Serial number, MAC address, online key and video standard
static void updateFactoryChecksum(void) {
    EepromCRC(editeeprom->Checksum2, editeeprom->SerialNumber, 0x28);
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
        updateFactoryChecksum();
    }
}

void editOnlineKey(void* ignored) {
    if (editHexField(editeeprom->OnlineKey, sizeof(editeeprom->OnlineKey))) {
        updateFactoryChecksum();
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
    updateFactoryChecksum();
}

void editHDDKey(void* ignored) {
    uint8_t                     decrypted[0x30];
    const EEPROM_EncryptVersion version = decryptEEPROMData((uint8_t*)editeeprom, decrypted);

    if (version == EEPROM_EncryptInvalid) {
        showNotChanged("It can't be decrypted. Restore or fix it first.");
        return;
    }

    // Connected drives are locked again with the new key when saving. Nothing can be done for the others.
    if (ConfirmDialog("Drives that aren't connected\n\2stay locked with the old key!")) {
        if (editHexField(&decrypted[offsetof(EEPROMDATA, HDDKkey)], sizeof(editeeprom->HDDKkey))) {
            encryptEEPROMData(decrypted, editeeprom, version);
        }
    }
}

static bool isEEPROMSize(const uint32_t size) {
    return size == sizeof(EEPROMDATA);
}

static void useEEPROMFile(uint8_t* buffer, const uint32_t size, const char* name) {
    UiHeader("Load EEPROM image from file");
    updateEEPROMEditBufferFromInputBuffer(buffer, size, true);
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

int updateEEPROMEditBufferFromInputBuffer(uint8_t* buffer, uint32_t size, bool verbose) {
    int                   res = 0;
    EEPROM_EncryptVersion newVersion, hostVersion = EEPROM_EncryptInvalid;
    uint8_t               decryptedData[0x30];
    EEPROMDATA            result;

    if (buffer == NULL) {
        res = -4;
    } else if (size != sizeof(EEPROMDATA)) {
        res = -3;
    } else {
        newVersion = EepromSanityCheck((EEPROMDATA*)buffer);
        debugSPIPrint(DEBUG_GENERAL_UI, "Input EEPROM image version : %u\n", newVersion);

        if (newVersion >= EEPROM_EncryptV1_0 && newVersion <= EEPROM_EncryptV1_6) { // Current content in eeprom is valid.
            memcpy(&result, buffer, sizeof(EEPROMDATA));
            memset(decryptedData, 0, 0x30);
            decryptEEPROMData((uint8_t*)&result, decryptedData);

            // Prepare to encrypt for the right motherboard version
            switch (getMotherboardRevision()) {
            case XboxMotherboardRevision_DEBUGKIT:
            case XboxMotherboardRevision_DEVKIT:
            case XboxMotherboardRevision_1_0:
                hostVersion = EEPROM_EncryptV1_0;
                break;
            case XboxMotherboardRevision_1_1:
            case XboxMotherboardRevision_1_2:
            case XboxMotherboardRevision_1_4:
                hostVersion = EEPROM_EncryptV1_1;
                break;
            case XboxMotherboardRevision_1_6:
                hostVersion = EEPROM_EncryptV1_6;
                break;
            case XboxMotherboardRevision_UNKNOWN:
                hostVersion = EEPROM_EncryptInvalid;
                res         = -4;
                goto endExec;
                break;
            }

            if (hostVersion == newVersion || ConfirmDialog("EEPROM versions mismatch!\n\2Continue anyway?")) {
                debugSPIPrint(DEBUG_GENERAL_UI, "Encrypt new image into version : %u\n", hostVersion);
                encryptEEPROMData(decryptedData, &result, hostVersion);

                // Save back to EEprom
                memcpy((uint8_t*)editeeprom, &result, sizeof(EEPROMDATA));

                // Recalculate checksums to be nice.
                EepromCRC((uint8_t*)editeeprom->Checksum2, (uint8_t*)editeeprom->SerialNumber, 0x28);
                EepromCRC((uint8_t*)editeeprom->Checksum3, (uint8_t*)editeeprom->TimeZoneBias, 0x5b);
            } else {
                res = -2;
            }
        } else // Content of new EEPROM image is not valid.
        {
            res = -1; // loaded EEPROM image is not valid
        }
    }
endExec:
    if (verbose) {
        if (res == 0) {
            printk("\n\nSuccess!.\nEEPROM image successfully loaded to modified EEPROM buffer.");
        } else {
            printk("\n\nError!");
            if (res == -1) {
                printk("\nInvalid EEPROM image file.");
            } else if (res == -2) {
                printk("\nAborted operation.");
            } else if (res == -3) {
                printk("\nEEPROM image file size wrong.");
            } else {
                printk("\nUnknown EEPROM error.");
            }
        }
    }

    return res;
}
