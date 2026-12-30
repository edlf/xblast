// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _TEXTMENU_H_
#define _TEXTMENU_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct TEXTMENUITEM;
struct TEXTMENU;

#define MENUCAPTIONSIZE 73
#define NOSELECTERROR   1

// In pixels
#define MENU_MARGIN 50                                                    // On both sides of what's in a menu
#define MENU_INDENT (2 * MENU_MARGIN + SCROLL_BAR_GAP + SCROLL_BAR_WIDTH) // What items leave free, for setFittingCaption()

extern int breakOutOfMenu;

typedef struct TEXTMENUITEM {
    char caption[MENUCAPTIONSIZE + 1];
    char value[MENUCAPTIONSIZE + 1]; // Shown after the caption
    // What A, the directions and the triggers do, each with what its function gets. Nothing happens if it's NULL.
    void (*action)(void*);
    void* actionData;
    bool  freesActionData; // Together with the menu. The other ones are never freed.
    void (*leftAction)(void*);
    void (*rightAction)(void*);
    void* leftData;
    void* rightData;
    void (*leftTriggerAction)(void*);
    void (*rightTriggerAction)(void*);
    void*                leftTriggerData;
    void*                rightTriggerData;
    uint8_t              noSelect;
    bool                 isWarning; // Drawn in red, but can still be selected
    // Next / previous menu items within this menu
    struct TEXTMENUITEM* previousMenuItem;
    struct TEXTMENUITEM* nextMenuItem;
    // Menu opened by this item, freed with it
    struct TEXTMENU*     childMenu;
} TEXTMENUITEM;

// Where a column goes when a menu is drawn as a table
typedef struct {
    uint16_t x; // In pixels from the left of the table. Left edge, or right edge if rightAligned is set
    bool     rightAligned;
} TEXTMENUCOLUMN;

typedef struct TEXTMENU {
    // Menu title e.g. "Main Menu"
    char                  caption[MENUCAPTIONSIZE + 1];
    // A pointer to the first item of the linked list of menuitems that
    // make up this menu.
    TEXTMENUITEM*         firstMenuItem;
    int                   visibleCount;
    bool                  smallChars;
    bool                  hideUncommittedChangesLabel;
    bool                  hasValueColumn; // Draws the values on the right, in square brackets
    bool                  hasBorder;      // As wide as the screen, with room for visibleCount items
    uint32_t              left;           // Where the items start if hasValueColumn is set. Set by TextMenu().
    uint32_t              width;          // From there to where the values end. Also set by TextMenu().
    // Optional, draws the menu as a table using small characters. Cells are separated by \t in
    // columnTitles and in the items (caption followed by value).
    const TEXTMENUCOLUMN* columns;
    uint32_t              columnCount;
    uint32_t              tableWidth; // In pixels, the table is centered on the screen
    const char*           columnTitles;
    // Optional, "Status: " and this in its own color, right above the table
    const char*           status;
    uint32_t              statusColor;
} TEXTMENU;

// Memory for a part of a menu, filled with 0. If there is none left, it shows an error and never returns.
void*         allocateForMenu(size_t size);

TEXTMENU*     newTextMenu(const char* caption);

// These create an entry at the end of the menu. It's returned for anything else that needs to be set.
TEXTMENUITEM* addMenuItem(TEXTMENU* menu, const char* caption, void (*action)(void*), void* data);
// Opens another menu, which is freed with this one.
TEXTMENUITEM* addChildMenu(TEXTMENU* menu, const char* caption, TEXTMENU* childMenu);
// action gets a pointer to a copy of value, freed with the menu.
TEXTMENUITEM* addMenuItemWithValue(TEXTMENU* menu, const char* caption, void (*action)(void*), int value);
// value is shown after the caption. The functions get its text, to update it. select can be NULL.
TEXTMENUITEM* addMenuSetting(TEXTMENU* menu, const char* caption, const char* value, void (*select)(void*), void (*left)(void*), void (*right)(void*));
// Same, going left and right also works with the triggers.
TEXTMENUITEM* addMenuSlider(TEXTMENU* menu, const char* caption, const char* value, void (*left)(void*), void (*right)(void*));
// Fill a zeroed caption with something that fits on the screen, which has indent pixels that stay free. Names that are too long lose their
// middle part, and what can't be shown becomes a question mark.
void          setFittingCaption(char* caption, const char* text, uint32_t indent);
// How many items a menu with big characters has room for. More than the default visibleCount if the screen is taller than 480 lines.
int           getFittingItemCount(void);
// Shows as many rows of a table as the screen has room for. Its status has to be there already.
void          useTableHeight(TEXTMENU* menu);
// What a function of a Yes/No setting calls to update its text
void          setMenuToggleText(void* itemStr, bool enabled);
// Yes/No setting
TEXTMENUITEM* addMenuToggle(TEXTMENU* menu, const char* caption, bool enabled, void (*toggle)(void*));
void          TextMenu(TEXTMENU* menu, TEXTMENUITEM* selectedItem);
#endif
