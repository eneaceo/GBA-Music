#ifndef RENDER_H
#define RENDER_H

#include "tonc.h"

/*
 * Font sheet layout (graphics/font.png)
 * -------------------------------------
 * A grid of FONT_CELL_W x FONT_CELL_H cells, FONT_COLUMNS per row, holding the
 * characters FONT_FIRST_CHAR .. FONT_FIRST_CHAR + FONT_CHAR_COUNT - 1 in order
 * (by default 16x7 cells of 8x8 = 128x56 pixels: ASCII 32 ' ' to 127, then a row
 * of icons starting at code 0x80, see FONT_ICON_*).
 *
 * Palette index 0 is transparent, any other index is ink and gets drawn with the
 * text color. Glyphs can sit anywhere inside their cell: their width is measured
 * when the font is loaded, so the font is proportional. Empty cells are treated
 * as missing characters (lowercase falls back to the uppercase glyph).
 *
 * If you change the sheet size or the cell size, update these values.
 */
#define FONT_SHEET_WIDTH   128
#define FONT_CELL_W        8
#define FONT_CELL_H        8
#define FONT_COLUMNS       (FONT_SHEET_WIDTH / FONT_CELL_W)
#define FONT_FIRST_CHAR    32
#define FONT_CHAR_COUNT    112

#define FONT_LETTER_SPACING  1   // Pixels between glyphs
#define FONT_SPACE_WIDTH     4   // Advance for ' ' and missing characters

// Icons stored in the last row of the font sheet, usable inside any string
#define FONT_ICON_SONG_LOOP  "\x80"  // Repeat one song
#define FONT_ICON_ALBUM_LOOP "\x81"  // Repeat the whole album
#define FONT_ICON_PLAY       "\x82"  // Song playing
#define FONT_ICON_PAUSE      "\x83"  // Song paused
#define FONT_ICON_UP         "\x84"  // More songs above in the list
#define FONT_ICON_DOWN       "\x85"  // More songs below in the list

// Biggest aScale for the text functions
#define RENDER_MAX_SCALE  3

// The functions are in IWRAM (Render.iwram.c), too far from the cartridge code
// for a normal call
#define RENDER_FUNC  __attribute__((long_call))

// Pass as aOutline to draw text without outline (COLOR only uses the low 15 bits)
#define NO_OUTLINE  0x8000

// How dark the background image is drawn, so the text on top is readable
typedef enum
{
    BACKGROUND_FULL,    // Original image
    BACKGROUND_75,      // 75% brightness
    BACKGROUND_50,      // 50% brightness
} BackgroundDim;

// Must be called once before drawing text
RENDER_FUNC void InitRender(void);

//---------------------------------------------------------------------------------
// Background and shapes
//---------------------------------------------------------------------------------

// Brightness for DrawBackground() and the background of BeginOffscreen() (call it before both)
RENDER_FUNC void SetBackgroundDim(BackgroundDim aDim);

// Copies the whole background image to the screen
RENDER_FUNC void DrawBackground(void);

// Fills a rectangle with a solid color (clipped to the screen)
RENDER_FUNC void FillRect(int aX, int aY, int aWidth, int aHeight, COLOR aColor);

//---------------------------------------------------------------------------------
// Clipping and offscreen drawing
//---------------------------------------------------------------------------------

// Text is only drawn between the columns aX0 and aX1 - 1 (for scrolling texts)
RENDER_FUNC void SetTextClip(int aX0, int aX1);
RENDER_FUNC void ResetTextClip(void);

// Redrawing a part of the screen in place can flicker: between BeginOffscreen()
// and EndOffscreen() everything is drawn into a buffer holding the rows
// aY .. aY + aHeight - 1 (at most OFFSCREEN_MAX_ROWS, starting with the
// background), which is then copied to the screen at once.
#define OFFSCREEN_MAX_ROWS  40
RENDER_FUNC void BeginOffscreen(int aY, int aHeight);
RENDER_FUNC void EndOffscreen(void);

//---------------------------------------------------------------------------------
// Text
// aScale (1 to RENDER_MAX_SCALE) makes every font pixel aScale x aScale. aOutline is the color of a
// 1 pixel border around the text (or NO_OUTLINE), it goes 1 pixel outside the
// text box, keep that in mind when erasing.
//---------------------------------------------------------------------------------

// Draws aText at (aX, aY); returns the x where the text ends
RENDER_FUNC int DrawTextEx(const char *aText, int aX, int aY, COLOR aColor, int aScale, u16 aOutline);

// Width in pixels that DrawText would use for aText
RENDER_FUNC int TextWidthEx(const char *aText, int aScale);
RENDER_FUNC int TextWidth(const char *aText);

// Draws aText horizontally centered on the screen; returns the x where it starts
RENDER_FUNC int DrawTextCenteredEx(const char *aText, int aY, COLOR aColor, int aScale, u16 aOutline);
RENDER_FUNC int DrawTextCentered(const char *aText, int aY, COLOR aColor);

#endif
