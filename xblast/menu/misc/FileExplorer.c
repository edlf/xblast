// SPDX-License-Identifier: GPL-2.0-or-later

#include "FileExplorer.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "ConfirmDialog.h"
#include "FileOperations.h"
#include "MenuActions.h"
#include "OnScreenKeyboard.h"
#include "ProgressBar.h"
#include "ScrollBar.h"
#include "USBDrives.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "video.h"
#include <stdlib.h>

#define TITLE "File explorer"

#define HDD_DRIVES  4 // C:, E:, F: and G:. The USB drives come after them.
#define DRIVE_COUNT (HDD_DRIVES + USB_STORAGE_MAX_DRIVES)
#define MAX_LEVELS  32

// In pixels
#define MARGIN      40
#define COLUMN_GAP  12
#define PATH_TOP    80 // Under the title
#define LIST_TOP    110
#define LIST_BOTTOM 82 // From the bottom of the screen, like the next ones
#define COUNT_TOP   68
#define HELP_TOP    52
#define LINE_HEIGHT 16
#define SIZE_COLUMN 70

#define COLOR_SELECTED COLOR_YELLOW
#define COLOR_NORMAL   COLOR_WHITE
#define COLOR_INACTIVE COLOR_DARK_GRAY
#define COLOR_MARKED   COLOR_ORANGE
#define COLOR_HELP     COLOR_GRAY

typedef struct {
    Drive*    drive;               // NULL when the drives are listed
    DirEntry  folders[MAX_LEVELS]; // From the root to the one that's shown
    int       selections[MAX_LEVELS];
    int       level;

    DirEntry* entries; // For the list of drives, start is the index of the drive
    int       count;
    int       selected; // Where the cursor is
    int       firstVisible;

    bool      isMarked[FOLDER_MAX_ENTRIES]; // What the actions are for, if there are any
    int       markedCount;
} Panel;

typedef enum {
    ACTION_NONE,
    ACTION_COPY,
    ACTION_MOVE,
    ACTION_DELETE,
    ACTION_NEW_FOLDER,
} Action;

static Drive  drives[DRIVE_COUNT];
static Panel  panels[2];
static Panel *active, *other;
static Action chosenAction;

// What's on the screen while files are copied or deleted
static struct {
    const char* title;
    char        name[DIRENTRY_NAME_MAX + 10];
    uint32_t    nameTop, time;
    int         percent;
    bool        isShown;
} progress;

static void showError(const char* message) {
    UiHeader(TITLE);
    printk("\n%s\n", message);
    UIFooter();
}

// Drives

static bool isOpen(const Drive* drive) {
    return drive->partition != NULL || drive->volume != NULL;
}

static void closeDrive(Drive* drive) {
    CloseFATXPartition(drive->partition);
    free(drive->volume);
    memset(drive, 0, sizeof(*drive));
}

static void setRoot(Drive* drive, const char* name) {
    if (drive->volume != NULL) {
        drive->root = drive->volume->root;
    } else {
        drive->root.start = FATX_ROOT_FAT_CLUSTER;
    }
    drive->root.isDirectory = true;
    strcpy(drive->root.name, name);
}

static void openHDDDrives(void) {
    static const char* const names[HDD_DRIVES] = {"C:", "E:", "F:", "G:"};

    if (tsaHarddiskInfo[0].m_fDriveExists == 0 || tsaHarddiskInfo[0].m_fAtapi) {
        return;
    }
    for (int i = 0; i < HDD_DRIVES; i++) {
        drives[i].partition = FATXOpenDrive(0, names[i][0]);
        setRoot(&drives[i], names[i]);
    }
}

static bool openUSB(const uint32_t number, Drive* drive) {
    USB_STORAGE_INFO info;
    char             name[8];

    if (openUSBDrive(number, TITLE, &info) == false) {
        return false;
    }

    drive->partition = FATXOpenUSBDrive(number, &info);
    if (drive->partition == NULL) {
        drive->volume = malloc(sizeof(FATVolume));
        if (drive->volume == NULL || FATOpenUSBDrive(number, &info, drive->volume) == false) {
            closeDrive(drive);
            showError("No readable FAT, exFAT or FATX file system on this drive.");
            return false;
        }
        drive->volume->showHidden = true; // Folders with hidden files aren't empty
    }
    sprintf(name, "usb%u:", number);
    setRoot(drive, name);
    return true;
}

// Panels

static void listDrives(Panel* panel) {
    panel->drive = NULL;
    panel->level = 0;
    panel->count = 0;

    for (int i = 0; i < DRIVE_COUNT; i++) {
        DirEntry* entry = &panel->entries[panel->count];

        if (i < HDD_DRIVES) {
            if (isOpen(&drives[i]) == false) {
                continue;
            }
            *entry = drives[i].root;
        } else {
            if (UsbStorageIsAttached(i - HDD_DRIVES) == false) {
                continue;
            }
            snprintf(entry->name, sizeof(entry->name), "usb%d: %s", i - HDD_DRIVES, UsbStorageGetName(i - HDD_DRIVES));
        }
        entry->isDirectory = true;
        entry->start       = i;
        panel->count++;
    }
}

// Reads what a panel shows again.
static void loadPanel(Panel* panel) {
    memset(panel->isMarked, 0, sizeof(panel->isMarked));
    panel->markedCount = 0;

    if (panel->drive != NULL) {
        panel->count = readFolder(panel->drive, &panel->folders[panel->level], panel->entries, FOLDER_MAX_ENTRIES);
        if (panel->count < 0) {
            showError("Unable to read this folder.");
            panel->selected = 0;
            panel->drive    = NULL;
        } else {
            sortEntries(panel->entries, panel->count);
        }
    }
    if (panel->drive == NULL) {
        listDrives(panel);
    }
    if (panel->selected >= panel->count) {
        panel->selected = panel->count > 0 ? panel->count - 1 : 0;
    }
}

static void enterDrive(const uint32_t index) {
    Drive* drive = &drives[index];

    if (index >= HDD_DRIVES) {
        DirEntry ignored;

        // It may be another one since it was opened. Both panels have to use the same.
        if (isOpen(drive) && (other->drive != drive || readFolder(drive, &drive->root, &ignored, 1) < 0)) {
            if (other->drive == drive) {
                other->drive    = NULL;
                other->selected = 0;
                loadPanel(other);
            }
            closeDrive(drive);
        }
        if (isOpen(drive) == false && openUSB(index - HDD_DRIVES, drive) == false) {
            loadPanel(active);
            return;
        }
    }

    active->drive      = drive;
    active->level      = 0;
    active->folders[0] = drive->root;
    active->selected   = 0;
    loadPanel(active);
}

static void enterFolder(const DirEntry* folder) {
    if (active->level + 1 == MAX_LEVELS) {
        showError("Too many folders inside each other.");
        return;
    }
    active->selections[active->level]  = active->selected;
    active->folders[active->level + 1] = *folder;
    active->level++;
    active->selected = 0;
    loadPanel(active);
}

// Returns false if there's nothing above.
static bool leaveFolder(void) {
    if (active->drive == NULL) {
        return false;
    }
    if (active->level == 0) {
        active->drive    = NULL;
        active->selected = 0;
    } else {
        active->level--;
        active->selected = active->selections[active->level];
    }
    loadPanel(active);
    return true;
}

// Drawing

static void drawAt(const uint32_t x, const uint32_t y, const uint32_t color, const char* text) {
    VIDEO_CURSOR_POSX = x;
    VIDEO_CURSOR_POSY = y;
    VIDEO_ATTR        = color;
    printk("%s", text);
}

// Leaves out the middle of what's too long. fitting must have room for DIRENTRY_NAME_MAX + 10 characters.
static void fitText(char* fitting, const char* text, const uint32_t width) {
    char     clean[DIRENTRY_NAME_MAX + 10];
    uint32_t length;

    for (length = 0; text[length] != '\0' && length < sizeof(clean) - 1; length++) {
        clean[length] = (text[length] < ' ' || text[length] > '~') ? '?' : text[length];
    }
    clean[length] = '\0';
    strcpy(fitting, clean);

    for (uint32_t kept = length; kept > 4 && BootVideoGetStringTotalWidth(fitting) > width; kept--) {
        const uint32_t tail = (kept - 4) / 2;
        const uint32_t head = kept - 4 - tail;

        memcpy(fitting, clean, head);
        strcpy(&fitting[head], "...");
        strcpy(&fitting[head + 3], &clean[length - tail]);
    }
}

static void getPath(const Panel* panel, char* path, const uint32_t width) {
    char longer[2 * DIRENTRY_NAME_MAX + 10];
    char text[DIRENTRY_NAME_MAX + 10];

    if (panel->drive == NULL) {
        strcpy(path, "Drives");
        return;
    }
    if (panel->level == 0) {
        sprintf(path, "%s\\", panel->folders[0].name);
        return;
    }

    // The end is what matters
    fitText(text, panel->folders[panel->level].name, width);
    for (int i = panel->level - 1; i >= 0; i--) {
        sprintf(longer, "%s\\%s", panel->folders[i].name, text);
        if (strlen(longer) >= sizeof(text) || BootVideoGetStringTotalWidth(longer) > width) {
            sprintf(longer, "...\\%s", text);
            fitText(text, longer, width);
            break;
        }
        strcpy(text, longer);
    }
    strcpy(path, text);
}

static void getSizeText(char* text, const uint32_t size) {
    if (size < 1024) {
        sprintf(text, "%u B", size);
    } else if (size < 1024 * 1024) {
        sprintf(text, "%u KB", size / 1024);
    } else {
        sprintf(text, "%u MB", size / (1024 * 1024));
    }
}

static int getVisibleCount(void) {
    return (vmode.height - LIST_TOP - LIST_BOTTOM) / LINE_HEIGHT;
}

static void drawPanel(Panel* panel) {
    const uint32_t margin     = BORDER_WIDTH + BORDER_GAP;
    const uint32_t panelWidth = (vmode.width - 2 * MARGIN - COLUMN_GAP) / 2;
    const uint32_t panelLeft  = panel == &panels[0] ? MARGIN : MARGIN + panelWidth + COLUMN_GAP;
    const uint32_t left       = panelLeft + margin;
    uint32_t       width      = panelWidth - 2 * margin;
    const int      rows       = getVisibleCount();
    char           text[DIRENTRY_NAME_MAX + 10], name[DIRENTRY_NAME_MAX + 5];

    getPath(panel, text, panelWidth);
    drawAt(panelLeft, PATH_TOP, panel == active ? COLOR_SELECTED : COLOR_INACTIVE, text);
    drawBorder(panelLeft, LIST_TOP - margin, panelWidth, rows * LINE_HEIGHT + 2 * margin, panel == active ? COLOR_SELECTED : COLOR_BORDER);

    if (panel->selected < panel->firstVisible) {
        panel->firstVisible = panel->selected;
    } else if (panel->selected >= panel->firstVisible + rows) {
        panel->firstVisible = panel->selected - rows + 1;
    }
    if (panel->count == 0) {
        drawAt(left, LIST_TOP, COLOR_INACTIVE, panel->drive == NULL ? "No drive connected" : "Empty folder");
    }

    if (panel->count > rows) {
        width -= SCROLL_BAR_WIDTH;
        drawScrollBar(left + width, LIST_TOP, rows * LINE_HEIGHT, panel->firstVisible, rows, panel->count);
        width -= SCROLL_BAR_GAP;
    }

    for (int i = panel->firstVisible; i < panel->count && i < panel->firstVisible + rows; i++) {
        const DirEntry* entry = &panel->entries[i];
        const uint32_t  y     = LIST_TOP + (i - panel->firstVisible) * LINE_HEIGHT;
        uint32_t        color = panel->isMarked[i] ? COLOR_MARKED : COLOR_NORMAL;

        if (panel != active) {
            color = COLOR_INACTIVE;
        } else if (i == panel->selected) {
            color = COLOR_SELECTED;
        }
        // Also with something else than the color, for the one with the cursor
        sprintf(name, entry->isDirectory && panel->drive != NULL ? "%s[%s]" : "%s%s", panel->isMarked[i] ? "* " : "", entry->name);
        fitText(text, name, width - (entry->isDirectory ? 0 : SIZE_COLUMN));
        drawAt(left, y, color, text);
        if (entry->isDirectory == false) {
            getSizeText(text, entry->size);
            drawAt(left + width - BootVideoGetStringTotalWidth(text), y, color, text);
        }
    }
}

static void draw(void) {
    BootVideoClearScreen(0, 0xffff);
    drawTitle(TITLE, COLOR_PURPLE); // As in menus
    drawPanel(&panels[0]);
    drawPanel(&panels[1]);
    if (active->markedCount > 0) {
        VIDEO_ATTR = COLOR_MARKED;
        centerScreenPrintk(vmode.height - COUNT_TOP, "%d selected", active->markedCount);
    }
    VIDEO_ATTR = COLOR_HELP;
    centerScreenPrintk(vmode.height - HELP_TOP, "A: open  X: select  Black: invert  Start: options  B: up  LT/RT: panel  Back: exit");
}

// Actions

// Only draws what changed, or the whole screen would flicker.
static bool showProgress(const char* name, uint64_t done, uint64_t total) {
    const int percent = total != 0 ? done * 100 / total : 0;
    char      text[DIRENTRY_NAME_MAX + 10];

    cromwellLoop(); // Reads the controllers
    if (progress.isShown && getElapsedTimeSince(progress.time) < 100) {
        return risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) != 1;
    }
    progress.time = getMS();
    fitText(text, name, vmode.width - 200);

    if (progress.isShown == false) {
        UiHeader(progress.title);
        printk("\n");
        progress.nameTop = VIDEO_CURSOR_POSY;
        centerScreenPrintk(progress.nameTop + 2 * LINE_HEIGHT, "Press Button 'B' to cancel.");
    }
    if (progress.isShown == false || strcmp(text, progress.name) != 0) {
        BootVideoClearScreen(progress.nameTop, progress.nameTop + LINE_HEIGHT);
        VIDEO_ATTR = COLOR_SELECTED;
        centerScreenPrintk(progress.nameTop, "%s", text);
        strcpy(progress.name, text);
    }
    if (percent < progress.percent) { // Moving: copied, now it's deleting
        BootVideoClearScreen(vmode.height - 100, vmode.height - 48);
    }
    if (total != 0 && (progress.isShown == false || percent != progress.percent)) {
        DisplayProgressBar(percent, 100, COLOR_PURPLE);
    }
    progress.percent = percent;
    progress.isShown = true;
    return risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) != 1;
}

static void startProgress(const char* title) {
    memset(&progress, 0, sizeof(progress));
    progress.title = title;
}

// If the other panel is in a folder that's about to be deleted, it goes back to where that one is.
static void leaveDeletedFolders(const DirEntry* files, const int count) {
    if (other->drive != active->drive) {
        return;
    }
    for (int i = 0; i < count; i++) {
        for (int level = 1; level <= other->level; level++) {
            if (files[i].isDirectory && other->folders[level].start == files[i].start) {
                other->level    = level - 1;
                other->selected = other->selections[level - 1];
            }
        }
    }
}

static bool confirmDelete(const DirEntry* files, const int count) {
    char name[DIRENTRY_NAME_MAX + 10], question[DIRENTRY_NAME_MAX + 80];
    bool hasFolder = false;

    for (int i = 0; i < count; i++) {
        hasFolder = hasFolder || files[i].isDirectory;
    }
    if (count == 1) {
        fitText(name, files[0].name, vmode.width / 3); // It's shown with big characters
        sprintf(question, "Delete \"%s\"?%s", name, hasFolder ? "\nEverything in this folder will be deleted too." : "");
    } else {
        sprintf(question, "Delete the %d selected?%s", count, hasFolder ? "\nEverything in the selected folders will be deleted too." : "");
    }
    return ConfirmDialog(question);
}

static void doAction(const Action action, const DirEntry* files, const int count) {
    const DirEntry* folder                        = &active->folders[active->level];
    const DirEntry* target                        = &other->folders[other->level];
    char            name[KEYBOARD_MAX_LENGTH + 1] = "";
    bool            result;

    switch (action) {
    case ACTION_COPY:
        startProgress("Copying");
        result = copyFiles(active->drive, files, count, other->drive, target, showProgress);
        break;
    case ACTION_MOVE:
        startProgress("Moving");
        result = copyFiles(active->drive, files, count, other->drive, target, showProgress);
        if (result) {
            leaveDeletedFolders(files, count);
            result = deleteFiles(active->drive, folder, files, count, showProgress);
        }
        break;
    case ACTION_DELETE:
        if (confirmDelete(files, count) == false) {
            return; // Nothing changed, they stay selected
        }
        leaveDeletedFolders(files, count);
        startProgress("Deleting");
        result = deleteFiles(active->drive, folder, files, count, showProgress);
        break;
    case ACTION_NEW_FOLDER:
        if (OnScreenKeyboard(name, KEYBOARD_MAX_LENGTH, 3, FULL_KEYBOARD) == false || name[0] == '\0') {
            return;
        }
        result = createFolder(active->drive, folder, name);
        break;
    default:
        return;
    }

    if (result == false) {
        showError(getFileError());
    }
    loadPanel(&panels[0]);
    loadPanel(&panels[1]);
}

static void chooseAction(void* action) {
    chosenAction   = *(int*)action;
    breakOutOfMenu = 1;
}

// Copies what the actions are for, the panel is read again before they end: what's marked, or else what's at the cursor.
static int getFiles(DirEntry* files) {
    int count = 0;

    for (int i = 0; i < active->count; i++) {
        if (active->markedCount > 0 ? active->isMarked[i] : i == active->selected) {
            files[count++] = active->entries[i];
        }
    }
    return count;
}

static void showActions(void) {
    DirEntry* files = malloc((active->markedCount + 1) * sizeof(DirEntry));
    TEXTMENU* menuPtr;
    int       count;

    if (files == NULL) {
        showError("Not enough memory.");
        return;
    }
    count   = getFiles(files);
    menuPtr = newTextMenu(TITLE);
    if (count > 0) {
        memset(menuPtr->szCaption, 0, sizeof(menuPtr->szCaption));
        if (active->markedCount > 0) {
            sprintf(menuPtr->szCaption, "%d selected", count);
        } else {
            setFittingCaption(menuPtr->szCaption, files[0].name, TITLE_INDENT);
        }
        if (other->drive != NULL) {
            addMenuItemWithValue(menuPtr, "Copy to the other panel", chooseAction, ACTION_COPY);
            addMenuItemWithValue(menuPtr, "Move to the other panel", chooseAction, ACTION_MOVE);
        }
        addMenuItemWithValue(menuPtr, "Delete", chooseAction, ACTION_DELETE);
    }
    addMenuItemWithValue(menuPtr, "New folder", chooseAction, ACTION_NEW_FOLDER);
    chosenAction = ACTION_NONE;
    ResetDrawChildTextMenu(menuPtr);

    doAction(chosenAction, files, count);
    free(files);
}

static void select(const int index) {
    active->selected = index >= active->count ? active->count - 1 : index;
    if (active->selected < 0) {
        active->selected = 0;
    }
}

// Goes to the next one, to mark several in a row.
static void toggleMark(void) {
    bool* isMarked = &active->isMarked[active->selected];

    if (active->drive == NULL || active->count == 0) {
        return;
    }
    *isMarked = *isMarked == false;
    active->markedCount += *isMarked ? 1 : -1;
    select(active->selected + 1);
}

static void invertMarks(void) {
    if (active->drive == NULL) {
        return;
    }
    for (int i = 0; i < active->count; i++) {
        active->isMarked[i] = active->isMarked[i] == false;
    }
    active->markedCount = active->count - active->markedCount;
}

static void activate(const int panel) {
    active = &panels[panel];
    other  = &panels[1 - panel];
}

static void openSelected(void) {
    DirEntry entry;

    if (active->count == 0) {
        return;
    }
    entry = active->entries[active->selected];
    if (active->drive == NULL) {
        enterDrive(entry.start);
    } else if (entry.isDirectory) {
        enterFolder(&entry);
    }
}

// Same buttons as the file manager of UnleashX. Left and right are for keyboards and remotes, they have no triggers.
static void explore(void) {
    draw();
    repeat_xpad_stop();

    while (cromwellLoop()) {
        if (repeat_xpad_BUTTON(TRIGGER_XPAD_PAD_UP) == 1) {
            select(active->selected - 1);
        } else if (repeat_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN) == 1) {
            select(active->selected + 1);
        } else if (repeat_xpad_BUTTON(TRIGGER_XPAD_STICK_UP) == 1) { // Before the triggers, Page Up is both
            select(active->selected - getVisibleCount());
        } else if (repeat_xpad_BUTTON(TRIGGER_XPAD_STICK_DOWN) == 1) {
            select(active->selected + getVisibleCount());
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1) {
            if (active == &panels[0]) {
                continue; // The triggers keep coming while they're held
            }
            activate(0);
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1) {
            if (active == &panels[1]) {
                continue;
            }
            activate(1);
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_X) == 1) {
            toggleMark();
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_BLACK) == 1) {
            invertMarks();
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1) {
            openSelected();
            repeat_xpad_stop();
        } else if (risefall_xpad_STATE(XPAD_STATE_START) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_WHITE) == 1) {
            if (active->drive != NULL) {
                showActions();
                repeat_xpad_stop();
            }
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1) {
            if (leaveFolder() == false) {
                return;
            }
        } else if (risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            return;
        } else {
            continue; // Nothing to draw
        }
        draw();
    }
}

void openFileExplorer(void* unused) {
    memset(drives, 0, sizeof(drives));
    memset(panels, 0, sizeof(panels));
    panels[0].entries = calloc(FOLDER_MAX_ENTRIES, sizeof(DirEntry));
    panels[1].entries = calloc(FOLDER_MAX_ENTRIES, sizeof(DirEntry));

    if (panels[0].entries != NULL && panels[1].entries != NULL) {
        openHDDDrives();
        activate(0);
        loadPanel(&panels[0]);
        loadPanel(&panels[1]);
        explore();
    } else {
        showError("Not enough memory.");
    }

    for (int i = 0; i < DRIVE_COUNT; i++) {
        closeDrive(&drives[i]);
    }
    free(panels[0].entries);
    free(panels[1].entries);
}
