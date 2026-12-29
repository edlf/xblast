// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _TEXTMENU_H_
#define _TEXTMENU_H_

#include <stdbool.h>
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
    // Menu item text
    char szCaption[MENUCAPTIONSIZE + 1];
    // Parameter value text
    char szParameter[MENUCAPTIONSIZE + 1];
    // Pointer to function to run when menu item selected.
    // If NULL, menuitem will not do anything when selected
    void (*functionPtr)(void*);
    // Pointer to data used by the function above.
    void* functionDataPtr;
    bool  dataPtrAlloc;
    // DataPtr below never get any allocated data
    void (*functionLeftPtr)(void*);
    void (*functionRightPtr)(void*);
    void* functionLeftDataPtr;
    void* functionRightDataPtr;
    void (*functionLTPtr)(void*);
    void (*functionRTPtr)(void*);
    void*                functionLTDataPtr;
    void*                functionRTDataPtr;
    uint8_t              noSelect;
    bool                 isWarning; // Drawn in red, but can still be selected
    // Next / previous menu items within this menu
    struct TEXTMENUITEM* previousMenuItem;
    struct TEXTMENUITEM* nextMenuItem;
    // Menu opened by this item, freed with it
    struct TEXTMENU*     childMenu;
    // Next item to free
    struct TEXTMENUITEM* nextAllocatedItem;
} TEXTMENUITEM;

// Where a column goes when a menu is drawn as a table
typedef struct {
    uint16_t x; // In pixels from the left of the table. Left edge, or right edge if rightAligned is set
    bool     rightAligned;
} TEXTMENUCOLUMN;

typedef struct TEXTMENU {
    // Menu title e.g. "Main Menu"
    char                  szCaption[MENUCAPTIONSIZE + 1];
    // A pointer to the first item of the linked list of menuitems that
    // make up this menu.
    TEXTMENUITEM*         firstMenuItem;
    // Every item that was added, including the ones that are hidden by changing the links between menu items
    TEXTMENUITEM*         firstAllocatedItem;
    int                   visibleCount;
    bool                  smallChars;
    bool                  hideUncommittedChangesLabel;
    bool                  hasValueColumn; // Draws the values on the right, in square brackets
    bool                  hasBorder;      // As wide as the screen, with room for visibleCount items
    uint32_t              left;           // Where the items start if hasValueColumn is set. Set by TextMenu().
    uint32_t              width;          // From there to where the values end. Also set by TextMenu().
    // Optional, draws the menu as a table using small characters. Cells are separated by \t in
    // columnTitles and in the items (szCaption followed by szParameter).
    const TEXTMENUCOLUMN* columns;
    uint32_t              columnCount;
    uint32_t              tableWidth; // In pixels, the table is centered on the screen
    const char*           columnTitles;
    uint32_t              rowHeight; // In pixels, set by fillScreenWithTable()
    // Optional, a line right above the table
    const char*           status;
    uint32_t              statusColor;
} TEXTMENU;

TEXTMENU*     newTextMenu(const char* caption);

// These create an entry at the end of the menu. It's returned for anything else that needs to be set.
TEXTMENUITEM* addMenuItem(TEXTMENU* menu, const char* caption, void (*function)(void*), void* data);
// Opens another menu, which is freed with this one.
TEXTMENUITEM* addChildMenu(TEXTMENU* menu, const char* caption, TEXTMENU* childMenu);
// function gets a pointer to a copy of value, freed with the menu.
TEXTMENUITEM* addMenuItemWithValue(TEXTMENU* menu, const char* caption, void (*function)(void*), int value);
// value is shown after the caption. The functions get its text, to update it. select can be NULL.
TEXTMENUITEM* addMenuSetting(TEXTMENU* menu, const char* caption, const char* value, void (*select)(void*), void (*left)(void*), void (*right)(void*));
// Same, going left and right also works with the triggers.
TEXTMENUITEM* addMenuSlider(TEXTMENU* menu, const char* caption, const char* value, void (*left)(void*), void (*right)(void*));
// Fill a zeroed caption with something that fits on the screen, which has indent pixels that stay free. Names that are too long lose their
// middle part, and what can't be shown becomes a question mark.
void          setFittingCaption(char* caption, const char* text, uint32_t indent);
// How many items a menu with big characters has room for. More than the default visibleCount if the screen is taller than 480 lines.
int           getFittingItemCount(void);
// Makes a table as high as the screen allows: shows as many rows as there's room for, and spreads them if there are few.
// Its items and its status have to be there already.
void          fillScreenWithTable(TEXTMENU* menu);
// What a function of a Yes/No setting calls to update its text
void          setMenuToggleText(void* itemStr, bool enabled);
// Yes/No setting
TEXTMENUITEM* addMenuToggle(TEXTMENU* menu, const char* caption, bool enabled, void (*toggle)(void*));
void          TextMenu(TEXTMENU* menu, TEXTMENUITEM* selectedItem);
#endif
