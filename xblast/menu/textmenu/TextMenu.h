#ifndef _TEXTMENU_H_
#define _TEXTMENU_H_

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include <stdbool.h>
#include <stdint.h>
struct TEXTMENUITEM;
struct TEXTMENU;

#define MENUCAPTIONSIZE 73
#define NOSELECTERROR   1

extern int breakOutOfMenu;

typedef struct TEXTMENUITEM {
    // Menu item text
    char szCaption[MENUCAPTIONSIZE + 1];
    // Parameter value text
    char szParameter[MENUCAPTIONSIZE + 1];
    // Pointer to function to run when menu item selected.
    // If NULL, menuitem will not do anything when selected
    void (*functionPtr)(void *);
    // Pointer to data used by the function above.
    void *functionDataPtr;
    bool  dataPtrAlloc;
    // DataPtr below never get any allocated data
    void (*functionLeftPtr)(void *);
    void (*functionRightPtr)(void *);
    void *functionLeftDataPtr;
    void *functionRightDataPtr;
    void (*functionLTPtr)(void *);
    void (*functionRTPtr)(void *);
    void                *functionLTDataPtr;
    void                *functionRTDataPtr;
    uint8_t              noSelect;
    bool                 isWarning; // Drawn in red, but can still be selected
    // Next / previous menu items within this menu
    struct TEXTMENUITEM *previousMenuItem;
    struct TEXTMENUITEM *nextMenuItem;
    // Menu opened by this item, freed with it
    struct TEXTMENU     *childMenu;
    // Next item to free
    struct TEXTMENUITEM *nextAllocatedItem;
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
    TEXTMENUITEM         *firstMenuItem;
    // Every item that was added, including the ones that are hidden by changing the links between menu items
    TEXTMENUITEM         *firstAllocatedItem;
    uint32_t              timeout;
    int                   visibleCount;
    bool                  smallChars;
    bool                  hideUncommittedChangesLabel;
    // Optional, draws the menu as a table using small characters. Cells are separated by \t in
    // columnTitles and in the items (szCaption followed by szParameter).
    const TEXTMENUCOLUMN *columns;
    uint32_t              columnCount;
    uint32_t              tableWidth; // In pixels, the table is centered on the screen
    const char           *columnTitles;
} TEXTMENU;

extern char   bypassConfirmDialog[50];

TEXTMENU     *newTextMenu(const char *caption);

// These create an entry at the end of the menu. It's returned for anything else that needs to be set.
TEXTMENUITEM *addMenuItem(TEXTMENU *menu, const char *caption, void (*function)(void *), void *data);
// Opens another menu, which is freed with this one.
TEXTMENUITEM *addChildMenu(TEXTMENU *menu, const char *caption, TEXTMENU *childMenu);
// function gets a pointer to a copy of value, freed with the menu.
TEXTMENUITEM *addMenuItemWithValue(TEXTMENU *menu, const char *caption, void (*function)(void *), int value);
// value is shown after the caption. The functions get its text, to update it. select can be NULL.
TEXTMENUITEM *addMenuSetting(TEXTMENU *menu, const char *caption, const char *value, void (*select)(void *), void (*left)(void *), void (*right)(void *));
// Same, going left and right also works with the triggers.
TEXTMENUITEM *addMenuSlider(TEXTMENU *menu, const char *caption, const char *value, void (*left)(void *), void (*right)(void *));
// Fill a zeroed caption with something that fits on the screen, next to indent pixels. Names that are too long lose their
// middle part, and what can't be shown becomes a question mark.
void          setFittingCaption(char *caption, const char *text, uint32_t indent);
// What a function of a Yes/No setting calls to update its text
void          setMenuToggleText(void *itemStr, bool enabled);
// Yes/No setting
TEXTMENUITEM *addMenuToggle(TEXTMENU *menu, const char *caption, bool enabled, void (*toggle)(void *));
void          TextMenu(TEXTMENU *menu, TEXTMENUITEM *selectedItem);
#endif
