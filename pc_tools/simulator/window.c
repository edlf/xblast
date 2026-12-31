// SPDX-License-Identifier: GPL-2.0-or-later

// The window, keyboard and options of the simulator. XBlast OS runs in another program, see shared.h.

#define _GNU_SOURCE
#include "lib/misc/fontvga.h"
#include "shared.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipRegisters.h"
#include <SDL.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define BAR_HEIGHT 96 // Below the picture, for the LCD and the LED

#define COLOR_BAR      0x202020
#define COLOR_LCD      0x1040C0
#define COLOR_LCD_OFF  0x303030
#define COLOR_LCD_TEXT 0xFFFFFF
#define COLOR_TEXT     0xA0A0A0

#define LED_STEP_MS  250
#define KEY_TIME_MS  60 // With --keys
#define KEY_PAUSE_MS 250

typedef struct {
    const char* name;
    uint32_t    value;
} Choice;

static const Choice modchips[] = {
    {    "xblast",             MODCHIP_ID_V1},
    {"preedition", MODCHIP_ID_V1_PRE_EDITION},
    {        "xt",             MODCHIP_ID_XT},
    {   "smartxx",          MODCHIP_ID_XXOPX},
    {  "xecuter3",             MODCHIP_ID_X3},
    {    "xenium",         MODCHIP_ID_XENIUM},
    {     "modxo",          MODCHIP_ID_MODXO},
    {      "none",        MODCHIP_ID_UNKNOWN},
    {        NULL,                         0}
};

static const Choice revisions[] = {
    {"1.0", XboxMotherboardRevision_1_0},
    {"1.1", XboxMotherboardRevision_1_1},
    {"1.2", XboxMotherboardRevision_1_2},
    {"1.4", XboxMotherboardRevision_1_4},
    {"1.6", XboxMotherboardRevision_1_6},
    { NULL,                           0}
};

// See getAvType()
static const Choice cables[] = {
    {"composite", 6},
    {   "svideo", 4},
    {    "scart", 0},
    {     "hdtv", 1},
    {      "vga", 7},
    {       NULL, 0}
};

static const Choice ramSizes[] = {
    { "64",  64},
    {"128", 128},
    {"256", 256},
    { NULL,   0}
};

static Shared*       shared;
static int           sharedFile;
static pid_t         xbox;

static SDL_Window*   window;
static SDL_Renderer* renderer;
static SDL_Texture*  texture;
static uint32_t*     image; // The picture and the bar
static uint32_t      imageWidth, imageHeight;

// --keys and --screenshot
static const char*   keys;
static const char*   screenshotName;

static void          showHelp(void) {
    printf("Shows XBlast OS in a window, on a simulated Xbox.\n\n"
                             "  --modchip NAME     xblast (default), preedition, xt, smartxx, xecuter3, xenium, modxo or none\n"
                             "  --revision NUMBER  Of the Xbox: 1.0 (default), 1.1, 1.2, 1.4 or 1.6\n"
                             "  --cable NAME       composite (default), svideo, scart, hdtv or vga\n"
                             "  --ram SIZE         64 (default), 128 or 256\n"
                             "  --xbe              Started from the XBE instead of the modchip\n"
                             "  --new              Forgets the settings, the EEPROM and what's on the hard drive\n"
                             "  --unformatted      Same, with an empty hard drive\n"
                             "  --keys LIST        Presses these: \"Down,Return,1000,Escape\". A number waits, in ms.\n"
                             "  --screenshot FILE  Saves the picture as a BMP file after --keys, then ends\n\n"
                             "Keys: Arrows  Enter: A  Esc: B  X  Y  K: Black  W: White  PageUp/PageDown: triggers\n"
                             "      S: Start  F2: Back  Home/End: first and last entry  F12: saves the picture\n\n"
                             "The settings, the EEPROM and the hard drive are in output/simulator/.\n");
}

static void fail(const char* text, const char* detail) {
    fprintf(stderr, "%s: %s\n", text, detail);
    if (xbox > 0) {
        kill(xbox, SIGKILL);
    }
    exit(1);
}

// ---- Options ----

static uint32_t getChoice(const Choice* choices, const char* option, const char* name) {
    for (const Choice* choice = choices; choice->name != NULL; choice++) {
        if (name != NULL && strcmp(choice->name, name) == 0) {
            return choice->value;
        }
    }
    fail("See --help, wrong value for", option);
    return 0;
}

static void readOptions(int argc, char** argv) {
    shared->modchip  = MODCHIP_ID_V1;
    shared->revision = XboxMotherboardRevision_1_0;
    shared->avPack   = 6;
    shared->ramSize  = 64;

    for (int i = 1; i < argc; i++) {
        const char* const option = argv[i];
        const char* const value  = argv[i + 1]; // NULL after the last one

        if (strcmp(option, "--xbe") == 0) {
            shared->isXBE = 1;
            continue;
        }
        if (strcmp(option, "--new") == 0) {
            shared->isNew = 1;
            continue;
        }
        if (strcmp(option, "--unformatted") == 0) {
            shared->isNew         = 1;
            shared->isUnformatted = 1;
            continue;
        }
        if (strcmp(option, "--help") == 0) {
            showHelp();
            exit(0);
        }

        // The others have a value
        if (strcmp(option, "--modchip") == 0) {
            shared->modchip = getChoice(modchips, option, value);
        } else if (strcmp(option, "--revision") == 0) {
            shared->revision = getChoice(revisions, option, value);
        } else if (strcmp(option, "--cable") == 0) {
            shared->avPack = getChoice(cables, option, value);
        } else if (strcmp(option, "--ram") == 0) {
            shared->ramSize = getChoice(ramSizes, option, value);
        } else if (strcmp(option, "--keys") == 0 && value != NULL) {
            keys = value;
        } else if (strcmp(option, "--screenshot") == 0 && value != NULL) {
            screenshotName = value;
        } else {
            fail("See --help, unknown option or missing value", option);
        }
        i++;
    }
}

// ---- The program of XBlast OS ----

static void createShared(void) {
    sharedFile = memfd_create("simulator", 0);
    if (sharedFile < 0 || ftruncate(sharedFile, sizeof(Shared)) != 0) {
        fail("Unable to create", "shared memory");
    }
    shared = mmap(NULL, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, sharedFile, 0);
    if (shared == MAP_FAILED) {
        fail("Unable to use", "shared memory");
    }
}

// It's in the same folder as this one
static void startXbox(void) {
    char  path[1000], number[20];
    char* end;
    int   length                  = readlink("/proc/self/exe", path, sizeof(path) - 100);

    path[length < 0 ? 0 : length] = '\0';
    end                           = strrchr(path, '/');
    strcpy(end == NULL ? path : end + 1, "simulatorXbox");
    sprintf(number, "%d", sharedFile);

    shared->reportCount = 0;
    xbox                = fork();
    if (xbox == 0) {
        execl(path, path, number, NULL);
        perror(path);
        _exit(1);
    }
    if (xbox < 0) {
        fail("Unable to start", path);
    }
}

// Returns false once it has ended. A reset starts it again.
static bool isXboxRunning(void) {
    int status;

    if (waitpid(xbox, &status, WNOHANG) != xbox) {
        return true;
    }
    xbox = 0;
    if (WIFEXITED(status) && WEXITSTATUS(status) == EXIT_RESET && shared->isClosing == 0) {
        startXbox();
        return true;
    }
    if (WIFEXITED(status) == false || WEXITSTATUS(status) != EXIT_POWER_OFF) {
        fail("XBlast OS stopped", "the reason should be above");
    }
    return false;
}

// It saves the settings first. That's not possible while it waits for something.
static void stopXbox(void) {
    shared->isClosing = 1;
    for (int i = 0; i < 200 && xbox != 0; i++) {
        SDL_Delay(10);
        isXboxRunning();
    }
    if (xbox != 0) {
        kill(xbox, SIGKILL);
    }
}

// ---- Picture ----

static void fillRectangle(int left, int top, int width, int height, uint32_t color) {
    for (int y = top; y < top + height; y++) {
        for (int x = left; x < left + width; x++) {
            image[y * imageWidth + x] = color;
        }
    }
}

// With the font of XBlast OS
static void drawCharacter(int left, int top, char character, uint32_t color) {
    if (character < FONT_FIRST_CHAR || character > FONT_LAST_CHAR) {
        return;
    }
    for (int y = 0; y < FONT_HEIGHT; y++) {
        for (int x = 0; x < 8; x++) {
            if (fontGlyphs[character - FONT_FIRST_CHAR].rows[y] & (0x80 >> x)) {
                image[(top + y) * imageWidth + left + x] = color;
            }
        }
    }
}

static void drawText(int left, int top, const char* text) {
    for (; *text != '\0'; text++) {
        drawCharacter(left, top, *text, COLOR_TEXT);
        left += *text == ' ' ? 6 : fontGlyphs[*text - FONT_FIRST_CHAR].width;
    }
}

static void drawLCD(int top) {
    fillRectangle(16, top + 8, LCD_LENGTH * 9 + 16, LCD_LINES * 18 + 8, shared->lcdLines > 0 ? COLOR_LCD : COLOR_LCD_OFF);
    for (int line = 0; line < shared->lcdLines && line < LCD_LINES; line++) {
        for (int i = 0; i < shared->lcdLength && i < LCD_LENGTH; i++) {
            drawCharacter(24 + i * 9, top + 12 + line * 18, shared->lcd[line][i], COLOR_LCD_TEXT);
        }
    }
}

// The front LED repeats its 4 steps
static void drawLED(int top) {
    const int     step  = SDL_GetTicks() / LED_STEP_MS % 4;
    const uint8_t bits  = shared->ledSequence << step;
    const uint8_t red   = bits & 0x80 ? 0xFF : 0x30;
    const uint8_t green = bits & 0x08 ? 0xC0 : 0x30;

    fillRectangle(236, top + 12, 40, 12, red << 16 | green << 8 | 0x30);
    drawText(284, top + 10, "Front LED");
}

static void drawBar(int top) {
    fillRectangle(0, top, imageWidth, BAR_HEIGHT, COLOR_BAR);
    drawLCD(top);
    drawLED(top);
    drawText(236, top + 40, "Enter: A   Esc: B   X   Y   K: Black   W: White");
    drawText(236, top + 62, "S: Start   F2: Back   F12: save the picture");
}

static void resizeWindow(uint32_t width, uint32_t height) {
    if (width == imageWidth && height == imageHeight) {
        return;
    }
    imageWidth  = width;
    imageHeight = height;
    free(image);
    image = calloc(width * height, 4);
    if (texture != NULL) {
        SDL_DestroyTexture(texture);
    }
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (image == NULL || texture == NULL) {
        fail("Unable to show the picture", SDL_GetError());
    }
    SDL_SetWindowSize(window, width, height);
    SDL_RenderSetLogicalSize(renderer, width, height);
}

// What the palette of the GPU does, see drivers/video/ScreenSaver.c
static uint32_t dimColor(uint32_t color) {
    return ((color >> 16 & 0xff) / 3) << 16 | ((color >> 8 & 0xff) / 3) << 8 | (color & 0xff) / 3;
}

static void drawWindow(void) {
    const uint32_t width = shared->width, height = shared->height;

    if (width == 0 || height == 0 || width * height * 4 > PICTURE_SIZE) { // It's still starting
        SDL_RenderClear(renderer);
        SDL_RenderPresent(renderer);
        return;
    }
    resizeWindow(width, height + BAR_HEIGHT);
    for (uint32_t i = 0; i < width * height; i++) {
        image[i] = shared->isDimmed ? dimColor(shared->picture[i]) : shared->picture[i];
    }
    drawBar(height);

    SDL_UpdateTexture(texture, NULL, image, width * 4);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

static void savePicture(const char* name) {
    SDL_Surface* surface;

    if (image == NULL) {
        fail("There's no picture for", name);
    }
    surface = SDL_CreateRGBSurfaceWithFormatFrom(image, imageWidth, imageHeight, 32, imageWidth * 4, SDL_PIXELFORMAT_RGB888);
    if (surface == NULL || SDL_SaveBMP(surface, name) != 0) {
        fail("Unable to save the picture", SDL_GetError());
    }
    SDL_FreeSurface(surface);
    printf("Saved %s\n", name);
    fflush(stdout);
}

static void savePictureWithNumber(void) {
    static int number = 1;
    char       name[40];

    do {
        sprintf(name, "xblast%d.bmp", number);
        number++;
    } while (access(name, F_OK) == 0);
    savePicture(name);
}

// ---- Keyboard ----

// The keys of SDL have the same numbers as the ones of a USB keyboard
static void sendKeys(uint8_t modifiers, const uint8_t* held, int count) {
    uint8_t* const report = shared->reports[shared->reportCount % REPORT_COUNT];

    memset(report, 0, 8);
    report[0] = modifiers;
    memcpy(&report[2], held, count);
    shared->reportCount++;
}

static void sendHeldKeys(void) {
    const Uint8* const state   = SDL_GetKeyboardState(NULL);
    const bool         isShift = state[SDL_SCANCODE_LSHIFT] || state[SDL_SCANCODE_RSHIFT];
    uint8_t            held[6] = {0};
    int                count   = 0;

    for (int i = SDL_SCANCODE_A; i <= SDL_SCANCODE_KP_PERIOD && count < 6; i++) {
        if (state[i]) {
            held[count] = i;
            count++;
        }
    }
    sendKeys(isShift ? 0x02 : 0, held, count);
}

// The next key of --keys. Returns how long to wait after it, or -1 if there are no more.
static int pressNextKey(void) {
    char    name[40];
    int     length;
    uint8_t key;

    if (keys == NULL || *keys == '\0') {
        return -1;
    }
    length = strcspn(keys, ",");
    snprintf(name, sizeof(name), "%.*s", length, keys);
    keys += keys[length] == ',' ? length + 1 : length;

    if (strspn(name, "0123456789") == strlen(name) && strlen(name) > 1) { // With one digit it's a key
        return atoi(name);
    }
    key = SDL_GetScancodeFromName(name);
    if (key == SDL_SCANCODE_UNKNOWN) {
        fail("Unknown key", name);
    }
    if (key == SDL_SCANCODE_F12) {
        savePictureWithNumber();
        return 0;
    }
    sendKeys(0, &key, 1);
    SDL_Delay(KEY_TIME_MS);
    sendKeys(0, NULL, 0);
    return KEY_PAUSE_MS;
}

// ---- Main loop ----

static void openWindow(void) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fail("Unable to use SDL2", SDL_GetError());
    }
    window   = SDL_CreateWindow("XBlast OS", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 720, 480 + BAR_HEIGHT, SDL_WINDOW_RESIZABLE);
    renderer = window == NULL ? NULL : SDL_CreateRenderer(window, -1, 0);
    if (renderer == NULL) {
        fail("Unable to open a window", SDL_GetError());
    }
}

// Returns false when the window gets closed
static bool handleEvents(void) {
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT) {
            return false;
        }
        if ((event.type != SDL_KEYDOWN && event.type != SDL_KEYUP) || event.key.repeat) {
            continue;
        }
        if (event.key.keysym.scancode != SDL_SCANCODE_F12) {
            sendHeldKeys();
        } else if (event.type == SDL_KEYDOWN) {
            savePictureWithNumber();
        }
    }
    return true;
}

int main(int argc, char** argv) {
    Uint32 nextKeyTime = 0;

    createShared();
    readOptions(argc, argv);
    openWindow();
    startXbox();

    while (handleEvents() && isXboxRunning()) {
        drawWindow();
        SDL_Delay(15);

        // The first key waits for the picture
        if (image != NULL && (keys != NULL || screenshotName != NULL) && SDL_TICKS_PASSED(SDL_GetTicks(), nextKeyTime)) {
            const int pause = pressNextKey();

            if (pause < 0 && screenshotName != NULL) {
                drawWindow();
                savePicture(screenshotName);
                break;
            }
            nextKeyTime = SDL_GetTicks() + (pause < 0 ? 1000 : pause);
        }
    }
    if (xbox != 0) {
        stopXbox();
    }
    SDL_Quit();
    return 0;
}
