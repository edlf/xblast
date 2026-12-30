// SPDX-License-Identifier: GPL-2.0-or-later

#include "SMARTMenuActions.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "HDDInfoMenuActions.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "lib/cromwell/cromString.h"
#include "string.h"
#include "video.h"

void updateSMARTEntry(const SMARTEntry* entry) {
    sprintf(entry->text, "%s S.M.A.R.T.", driveInfo[entry->driveId].isSMARTEnabled ? "Disable" : "Enable");
}

void toggleSMART(void* smartEntry) {
    const SMARTEntry* entry = smartEntry;

    driveSetSMART(entry->driveId, driveInfo[entry->driveId].isSMARTEnabled == false);
    updateSMARTEntry(entry);
}

static const char* getSMARTStatus(uint8_t driveId, uint32_t* color) {
    switch (driveGetSMARTStatus(driveId)) {
    case 0:
        *color = COLOR_GREEN;
        return "OK";
    case 1:
        *color = COLOR_LIGHT_RED;
        return "NOK";
    default:
        *color = COLOR_GRAY;
        return "Unknown";
    }
}

#define SMART_ATTRIBUTE_COUNT 30

typedef struct {
    uint8_t  id; // 0 if not used
    uint16_t flags;
    uint8_t  value;
    uint8_t  worst;
    uint8_t  raw[6];
    uint8_t  reserved;
} __attribute__((packed)) SMARTAttribute;

typedef struct {
    uint8_t id;
    uint8_t threshold;
    uint8_t reserved[10];
} __attribute__((packed)) SMARTThreshold;

// Not standard, but these mean the same on most drives.
static const char*        getSMARTAttributeName(const uint8_t id) {
    static const struct {
        uint8_t     id;
        const char* name;
    } names[] = {
        {0x01,           "Read errors"},
        {0x02,            "Throughput"},
        {0x03,          "Spin up time"},
        {0x04,      "Start/stop count"},
        {0x05,   "Reallocated sectors"},
        {0x07,           "Seek errors"},
        {0x08,      "Seek performance"},
        {0x09,         "Power on time"},
        {0x0A,       "Spin up retries"},
        {0x0B,   "Calibration retries"},
        {0x0C,          "Power cycles"},
        {0xB7,  "Interface downshifts"},
        {0xB8,     "End to end errors"},
        {0xBB,  "Uncorrectable errors"},
        {0xBC,      "Command timeouts"},
        {0xBD,       "High fly writes"},
        {0xBE,   "Airflow temperature"},
        {0xBF,          "Shock errors"},
        {0xC0,    "Power off retracts"},
        {0xC1,           "Load cycles"},
        {0xC2,           "Temperature"},
        {0xC3,         "ECC corrected"},
        {0xC4,   "Reallocation events"},
        {0xC5,       "Pending sectors"},
        {0xC6, "Offline uncorrectable"},
        {0xC7,    "Cable (CRC) errors"},
        {0xC8,          "Write errors"},
        {0xE7,         "SSD life left"},
        {0xE9,              "SSD wear"},
        {0xF0,      "Head flying time"},
        {0xF1,         "Total written"},
        {0xF2,            "Total read"},
    };

    for (int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (names[i].id == id) {
            return names[i].name;
        }
    }
    return "Unknown";
}

static void printSMARTRawValue(char* text, const SMARTAttribute* attribute) {
    const uint32_t low  = attribute->raw[0] | (attribute->raw[1] << 8) | (attribute->raw[2] << 16) | ((uint32_t)attribute->raw[3] << 24);
    const uint32_t high = attribute->raw[4] | (attribute->raw[5] << 8);

    if (attribute->id == 0xC2 || attribute->id == 0xBE) {
        sprintf(text, "%u C", attribute->raw[0]); // The other bytes can be the lowest and highest temperatures
    } else if (high != 0) {
        sprintf(text, "0x%04X%08X", high, low); // Several values packed together
    } else {
        sprintf(text, "%u", low);
    }
}

#define SMART_TABLE_WIDTH 470

static const TEXTMENUCOLUMN smartColumns[] = {
    {                0, false}, // ID
    {               26, false}, // Attribute
    {              250,  true}, // Value
    {              300,  true}, // Worst
    {              350,  true}, // Limit
    {SMART_TABLE_WIDTH,  true}, // Raw
};

// status is NULL if S.M.A.R.T. isn't enabled
static void showSMARTProblem(const char* status, uint32_t statusColor) {
    UiHeader("Read S.M.A.R.T. values");
    VIDEO_ATTR = COLOR_WHITE;
    if (status != NULL) {
        printk("\n");
        centerScreenPrintTwoColors("Status: ", COLOR_WHITE, status, statusColor);
        VIDEO_ATTR = COLOR_WHITE;
        centerScreenPrintk(VIDEO_CURSOR_POSY, "Unable to read S.M.A.R.T. values.");
    } else {
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\nS.M.A.R.T. not enabled.\nPlease enable S.M.A.R.T. to use this feature.");
    }
    UIFooter();
}

// Most of the time they are in the same order as the attributes, but that's not guaranteed. 0 if there's none.
static uint8_t findThreshold(const SMARTThreshold* thresholds, uint8_t id) {
    for (int i = 0; i < SMART_ATTRIBUTE_COUNT; i++) {
        if (thresholds[i].id == id) {
            return thresholds[i].threshold;
        }
    }
    return 0;
}

static void addSMARTAttribute(TEXTMENU* menu, const SMARTAttribute* attribute, uint8_t threshold) {
    TEXTMENUITEM* item = addMenuItem(menu, "", NULL, NULL);
    char          raw[20];

    printSMARTRawValue(raw, attribute);
    sprintf(item->szCaption, "%02X\t%s", attribute->id, getSMARTAttributeName(attribute->id));
    sprintf(item->szParameter, "\t%u\t%u\t%u\t%s", attribute->value, attribute->worst, threshold, raw);
    item->isWarning = threshold != 0 && attribute->value <= threshold;
}

static TEXTMENU* newSMARTMenu(uint8_t driveId, const char* status, uint32_t statusColor) {
    TEXTMENU* menu = newTextMenu("");

    sprintf(menu->szCaption, "S.M.A.R.T. values : %s", getDriveName(driveId));
    menu->smallChars   = true;
    menu->status       = status;
    menu->statusColor  = statusColor;
    menu->columns      = smartColumns;
    menu->columnCount  = sizeof(smartColumns) / sizeof(smartColumns[0]);
    menu->tableWidth   = SMART_TABLE_WIDTH;
    menu->columnTitles = "ID\tAttribute\tValue\tWorst\tLimit\tRaw";
    return menu;
}

void ReadSMARTValues(void* drive) {
    const uint8_t         driveId = *(uint8_t*)drive;
    uint8_t               values[512], limits[512];
    const SMARTAttribute* attributes  = (const SMARTAttribute*)&values[2]; // After the version number
    const SMARTThreshold* thresholds  = (const SMARTThreshold*)&limits[2];
    const char*           status      = NULL;
    uint32_t              statusColor = COLOR_WHITE;
    TEXTMENU*             menu;

    if (driveInfo[driveId].isSMARTEnabled) {
        status = getSMARTStatus(driveId, &statusColor);
    }
    if (status == NULL || driveSMARTReadData(driveId, SMART_READ_VALUES, values) == false) {
        showSMARTProblem(status, statusColor);
        return;
    }
    if (driveSMARTReadData(driveId, SMART_READ_THRESHOLDS, limits) == false) { // Not every drive has them
        memset(limits, 0, sizeof(limits));
    }

    menu = newSMARTMenu(driveId, status, statusColor);
    for (int i = 0; i < SMART_ATTRIBUTE_COUNT; i++) {
        if (attributes[i].id != 0) {
            addSMARTAttribute(menu, &attributes[i], findThreshold(thresholds, attributes[i].id));
        }
    }
    if (menu->firstMenuItem == NULL) {
        addMenuItem(menu, "No values.", NULL, NULL);
    }
    useTableHeight(menu);

    ResetDrawChildTextMenu(menu);
}
