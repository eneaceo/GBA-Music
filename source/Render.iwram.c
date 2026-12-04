/*
 * Background and text drawing.
 *
 * The .iwram.c name makes devkitARM compile this file as ARM code and put it in
 * IWRAM (32-bit bus, no wait states), where it runs several times faster than
 * Thumb code from the cartridge. That's where the pixel loops of the program are.
 */
#include "tonc.h"

#include "Render.h"

// Generated at build time by grit from graphics/*.png (see graphics/*.grit)
#include "background.h"
#include "font.h"

#define SCREEN      ((COLOR *)vid_mem)
#define BACKGROUND  ((const COLOR *)backgroundBitmap)
#define FONT_PIXELS ((const u8 *)fontBitmap)

// A glyph row is kept as a bit mask (bit 0 = first column with ink), so the
// scaled and outlined versions are built with a few shifts. The scaled glyph
// plus its outline must fit in 32 bits.
#if FONT_CELL_W > 16 || FONT_CELL_W * RENDER_MAX_SCALE + 2 > 32
#error "The font cells are too wide: FONT_CELL_W * RENDER_MAX_SCALE + 2 must fit in 32 bits"
#endif
#define MAX_SCALED_ROWS  (FONT_CELL_H * RENDER_MAX_SCALE)

// Horizontal metrics and ink of every glyph, read from the font sheet in InitRender()
static u16 GlyphBits[FONT_CHAR_COUNT][FONT_CELL_H];
static u8  GlyphWidth[FONT_CHAR_COUNT];   // 0 = empty cell (missing character)

// Bits of a byte doubled: 0b101 -> 0b110011 (for the 2x text)
static u16 Double[256];

// Brightness used by DrawBackground() and BeginOffscreen()
static BackgroundDim CurrentDim = BACKGROUND_FULL;

// Where the drawing functions write: the screen, or the offscreen buffer holding
// the screen rows TargetY0..TargetY1-1 (see BeginOffscreen)
EWRAM_BSS ALIGN4 static COLOR Offscreen[SCREEN_WIDTH * OFFSCREEN_MAX_ROWS];
static COLOR *Target   = SCREEN;
static int    TargetY0 = 0;
static int    TargetY1 = SCREEN_HEIGHT;

// Horizontal range where text can be drawn (see SetTextClip)
static int ClipX0 = 0;
static int ClipX1 = SCREEN_WIDTH;

// Pointer to the pixel at column 0 of screen row aY in the current target
static inline COLOR *TargetRow(int aY)
{
    return Target + (aY - TargetY0) * SCREEN_WIDTH;
}

//---------------------------------------------------------------------------------
// Pixel loops
//---------------------------------------------------------------------------------

// Darkens two packed colors without mixing the R, G and B bits:
// 75% = c - c/4, 50% = c/2. The masks drop the bits shifted in from the next channel.
#define DIM_75(aPixels)  ((aPixels) - (((aPixels) >> 2) & 0x1CE71CE7))
#define DIM_50(aPixels)  (((aPixels) >> 1) & 0x3DEF3DEF)

// Copies aCount pixels of the background darkened with CurrentDim. aDst and aSrc
// have the same alignment (same column of two row-aligned bitmaps).
static void CopyBackground(COLOR *aDst, const COLOR *aSrc, int aCount)
{
    if (aCount <= 0)
        return;
    if ((u32)aDst & 2)   // Odd column: one pixel to reach a word boundary
    {
        u32 Pixel = *aSrc++;
        *aDst++ = (CurrentDim == BACKGROUND_75) ? DIM_75(Pixel) : (CurrentDim == BACKGROUND_50) ? DIM_50(Pixel) : Pixel;
        aCount--;
    }

    u32 *Dst = (u32 *)aDst;
    const u32 *Src = (const u32 *)aSrc;
    int Pairs = aCount >> 1;
    switch (CurrentDim)
    {
        case BACKGROUND_75: for (int Index = 0; Index < Pairs; Index++) Dst[Index] = DIM_75(Src[Index]); break;
        case BACKGROUND_50: for (int Index = 0; Index < Pairs; Index++) Dst[Index] = DIM_50(Src[Index]); break;
        default:            for (int Index = 0; Index < Pairs; Index++) Dst[Index] = Src[Index];         break;
    }

    if (aCount & 1)
    {
        u32 Pixel = aSrc[aCount - 1];
        aDst[aCount - 1] = (CurrentDim == BACKGROUND_75) ? DIM_75(Pixel) : (CurrentDim == BACKGROUND_50) ? DIM_50(Pixel) : Pixel;
    }
}

// Fills aCount pixels with aColor, two at a time
static inline void FillPixels(COLOR *aDst, int aCount, COLOR aColor)
{
    if (aCount <= 0)
        return;
    if ((u32)aDst & 2)
    {
        *aDst++ = aColor;
        aCount--;
    }
    u32 *Dst = (u32 *)aDst;
    u32 Pair = aColor | ((u32)aColor << 16);
    for (int Index = aCount >> 1; Index > 0; Index--)
        *Dst++ = Pair;
    if (aCount & 1)
        *(COLOR *)Dst = aColor;
}

// Draws the set bits of aBits (bit 0 = column aX) on a row, inside the text clip
static inline void DrawBits(COLOR *aRow, int aX, u32 aBits, COLOR aColor)
{
    if (aX < ClipX0)
    {
        int Skip = ClipX0 - aX;
        if (Skip >= 32)
            return;
        aBits >>= Skip;
        aX = ClipX0;
    }
    int Room = ClipX1 - aX;
    if (Room <= 0)
        return;
    if (Room < 32)
        aBits &= (1u << Room) - 1;

    for (COLOR *Pixel = aRow + aX; aBits; aBits >>= 1, Pixel++)
        if (aBits & 1)
            *Pixel = aColor;
}

//---------------------------------------------------------------------------------
// Font
//---------------------------------------------------------------------------------

static void MeasureGlyph(int aGlyph)
{
    const u8 *Cell = FONT_PIXELS + (aGlyph / FONT_COLUMNS) * FONT_CELL_H * FONT_SHEET_WIDTH
                                 + (aGlyph % FONT_COLUMNS) * FONT_CELL_W;
    int Left = FONT_CELL_W, Right = -1;

    for (int Row = 0; Row < FONT_CELL_H; Row++)
        for (int Col = 0; Col < FONT_CELL_W; Col++)
            if (Cell[Row * FONT_SHEET_WIDTH + Col])
            {
                Left  = MIN(Left, Col);
                Right = MAX(Right, Col);
            }

    if (Right < 0)
    {
        GlyphWidth[aGlyph] = 0;
        return;
    }

    GlyphWidth[aGlyph] = Right - Left + 1;
    for (int Row = 0; Row < FONT_CELL_H; Row++)
    {
        u32 Bits = 0;
        for (int Col = Left; Col <= Right; Col++)
            if (Cell[Row * FONT_SHEET_WIDTH + Col])
                Bits |= 1u << (Col - Left);
        GlyphBits[aGlyph][Row] = Bits;
    }
}

void InitRender(void)
{
    for (int Glyph = 0; Glyph < FONT_CHAR_COUNT; Glyph++)
        MeasureGlyph(Glyph);

    for (int Byte = 0; Byte < 256; Byte++)
    {
        u32 Bits = 0;
        for (int Bit = 0; Bit < 8; Bit++)
            if (Byte & (1 << Bit))
                Bits |= 3u << (2 * Bit);
        Double[Byte] = Bits;
    }
}

// Returns the glyph index for a character, or -1 if the font doesn't have it
static inline int FindGlyph(char aChar)
{
    int Glyph = (unsigned char)aChar - FONT_FIRST_CHAR;
    if (Glyph < 0 || Glyph >= FONT_CHAR_COUNT)
        return -1;

    if (GlyphWidth[Glyph] == 0 && aChar >= 'a' && aChar <= 'z')
        Glyph -= 'a' - 'A';

    return GlyphWidth[Glyph] ? Glyph : -1;
}

static inline int Advance(int aGlyph)
{
    return (aGlyph < 0) ? FONT_SPACE_WIDTH : GlyphWidth[aGlyph] + FONT_LETTER_SPACING;
}

// A glyph row stretched aScale times
static inline u32 ScaleBits(u32 aBits, int aScale)
{
    if (aScale == 1)
        return aBits;
    if (aScale == 2)
        return Double[aBits & 0xFF] | ((u32)Double[aBits >> 8] << 16);

    u32 Bits = 0;
    for (int Bit = 0; aBits; Bit += aScale, aBits >>= 1)
        if (aBits & 1)
            Bits |= ((1u << aScale) - 1) << Bit;
    return Bits;
}

// Glyph rows in screen pixels: aScale rows per font row. Returns the number of rows.
static int ScaledRows(int aGlyph, int aScale, u32 *aRows)
{
    int Count = 0;
    for (int Row = 0; Row < FONT_CELL_H; Row++)
    {
        u32 Bits = ScaleBits(GlyphBits[aGlyph][Row], aScale);
        for (int Repeat = 0; Repeat < aScale; Repeat++)
            aRows[Count++] = Bits;
    }
    return Count;
}

static void DrawGlyph(int aGlyph, int aX, int aY, COLOR aColor, int aScale)
{
    u32 Rows[MAX_SCALED_ROWS];
    int Count = ScaledRows(aGlyph, aScale, Rows);

    int Row0 = MAX(TargetY0 - aY, 0);
    int Row1 = MIN(Count, TargetY1 - aY);
    for (int Row = Row0; Row < Row1; Row++)
        if (Rows[Row])
            DrawBits(TargetRow(aY + Row), aX, Rows[Row], aColor);
}

// The glyph grown 1 pixel in every direction (its outline, painted before the glyph)
static void DrawGlyphOutline(int aGlyph, int aX, int aY, COLOR aColor, int aScale)
{
    u32 Rows[MAX_SCALED_ROWS + 2];
    int Count = ScaledRows(aGlyph, aScale, Rows + 1) + 2;
    Rows[0] = Rows[Count - 1] = 0;

    // Grow sideways (shifted 1 to the left, so bit 0 is the column aX - 1)...
    for (int Row = 0; Row < Count; Row++)
    {
        u32 Bits = Rows[Row] << 1;
        Rows[Row] = Bits | (Bits << 1) | (Bits >> 1);
    }

    // ...and up and down
    int Row0 = MAX(TargetY0 - (aY - 1), 0);
    int Row1 = MIN(Count, TargetY1 - (aY - 1));
    for (int Row = Row0; Row < Row1; Row++)
    {
        u32 Bits = Rows[Row];
        if (Row > 0)         Bits |= Rows[Row - 1];
        if (Row < Count - 1) Bits |= Rows[Row + 1];
        if (Bits)
            DrawBits(TargetRow(aY - 1 + Row), aX - 1, Bits, aColor);
    }
}

// One pass over the text, drawing the glyphs or their outlines. Returns the x where the text ends.
static int DrawTextPass(const char *aText, int aX, int aY, COLOR aColor, int aScale, bool aOutline)
{
    for (; *aText; aText++)
    {
        int Glyph = FindGlyph(*aText);
        int Width = Advance(Glyph) * aScale;

        // Only the glyphs inside the clip (the outline goes 1 pixel out)
        if (Glyph >= 0 && aX - 1 < ClipX1 && aX + Width + 1 > ClipX0)
        {
            if (aOutline)
                DrawGlyphOutline(Glyph, aX, aY, aColor, aScale);
            else
                DrawGlyph(Glyph, aX, aY, aColor, aScale);
        }
        aX += Width;
    }
    return aX;
}

int DrawTextEx(const char *aText, int aX, int aY, COLOR aColor, int aScale, u16 aOutline)
{
    aScale = CLAMP(aScale, 1, RENDER_MAX_SCALE + 1);   // CLAMP's max is exclusive

    // All the outlines first, so they never cover the next or previous glyph
    if (aOutline != NO_OUTLINE)
        DrawTextPass(aText, aX, aY, aOutline, aScale, true);
    return DrawTextPass(aText, aX, aY, aColor, aScale, false);
}

int TextWidthEx(const char *aText, int aScale)
{
    int Width = 0;
    for (; *aText; aText++)
        Width += Advance(FindGlyph(*aText));
    return Width * aScale;
}

int TextWidth(const char *aText)
{
    return TextWidthEx(aText, 1);
}

int DrawTextCenteredEx(const char *aText, int aY, COLOR aColor, int aScale, u16 aOutline)
{
    int X = (SCREEN_WIDTH - TextWidthEx(aText, aScale)) / 2;
    DrawTextEx(aText, X, aY, aColor, aScale, aOutline);
    return X;
}

int DrawTextCentered(const char *aText, int aY, COLOR aColor)
{
    return DrawTextCenteredEx(aText, aY, aColor, 1, NO_OUTLINE);
}

//---------------------------------------------------------------------------------
// Background and shapes
//---------------------------------------------------------------------------------

void SetBackgroundDim(BackgroundDim aDim)
{
    CurrentDim = aDim;
}

void DrawBackground(void)
{
    if (CurrentDim == BACKGROUND_FULL)
        memcpy32(SCREEN, backgroundBitmap, SCREEN_WIDTH * SCREEN_HEIGHT / 2);
    else
        CopyBackground(SCREEN, BACKGROUND, SCREEN_WIDTH * SCREEN_HEIGHT);
}

// Clips a rectangle against the screen columns and the target rows
static bool ClipRect(int *aX0, int *aY0, int *aX1, int *aY1, int aX, int aY, int aWidth, int aHeight)
{
    *aX0 = MAX(aX, 0);
    *aY0 = MAX(aY, TargetY0);
    *aX1 = MIN(aX + aWidth, SCREEN_WIDTH);
    *aY1 = MIN(aY + aHeight, TargetY1);
    return *aX0 < *aX1 && *aY0 < *aY1;
}

// Restores a rectangle from the background image (darkened with CurrentDim)
static void RestoreBackground(int aX, int aY, int aWidth, int aHeight)
{
    int X0, Y0, X1, Y1;
    if (!ClipRect(&X0, &Y0, &X1, &Y1, aX, aY, aWidth, aHeight))
        return;

    // Whole rows are contiguous: one copy
    if (X0 == 0 && X1 == SCREEN_WIDTH)
    {
        CopyBackground(TargetRow(Y0), BACKGROUND + Y0 * SCREEN_WIDTH, (Y1 - Y0) * SCREEN_WIDTH);
        return;
    }
    for (int Y = Y0; Y < Y1; Y++)
        CopyBackground(TargetRow(Y) + X0, BACKGROUND + Y * SCREEN_WIDTH + X0, X1 - X0);
}

void FillRect(int aX, int aY, int aWidth, int aHeight, COLOR aColor)
{
    int X0, Y0, X1, Y1;
    if (!ClipRect(&X0, &Y0, &X1, &Y1, aX, aY, aWidth, aHeight))
        return;

    for (int Y = Y0; Y < Y1; Y++)
        FillPixels(TargetRow(Y) + X0, X1 - X0, aColor);
}

//---------------------------------------------------------------------------------
// Clipping and offscreen drawing
//---------------------------------------------------------------------------------

void SetTextClip(int aX0, int aX1)
{
    ClipX0 = MAX(aX0, 0);
    ClipX1 = MIN(aX1, SCREEN_WIDTH);
}

void ResetTextClip(void)
{
    ClipX0 = 0;
    ClipX1 = SCREEN_WIDTH;
}

void BeginOffscreen(int aY, int aHeight)
{
    TargetY0 = CLAMP(aY, 0, SCREEN_HEIGHT);
    TargetY1 = MIN(TargetY0 + CLAMP(aHeight, 0, OFFSCREEN_MAX_ROWS + 1), SCREEN_HEIGHT);   // CLAMP's max is exclusive
    Target   = Offscreen;
    RestoreBackground(0, TargetY0, SCREEN_WIDTH, TargetY1 - TargetY0);
}

void EndOffscreen(void)
{
    if (Target != Offscreen)
        return;

    memcpy32(SCREEN + TargetY0 * SCREEN_WIDTH, Offscreen, (TargetY1 - TargetY0) * SCREEN_WIDTH / 2);
    Target   = SCREEN;
    TargetY0 = 0;
    TargetY1 = SCREEN_HEIGHT;
}
