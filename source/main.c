#include <string.h>

#include "tonc.h"
#include "AAS.h"

#include "Render.h"
#include "Album.h"

#define NO_SONG         (-1)
#define SONG_VOLUME     64
#define SONG_FREQUENCY  8000    // Sample rate of the .raw files (Hz)

// The GBA refreshes at 16777216 / 280896 = ~59.73 Hz.
// Seconds = Frames * 280896 / 16777216 = Frames * 4389 / 2^18 (no overflow for hours)
#define FRAMES_TO_SECONDS(aFrames)  (((u32)(aFrames) * 4389) >> 18)

// Colors
#define COLOR_TEXT      RGB15(31, 31, 31)   // White: main text
#define COLOR_SOFT      RGB15(22, 22, 22)   // Light grey: secondary text, lines
#define COLOR_ACCENT    RGB15(31, 29, 2)    // Yellow: selection, current song, active options
#define COLOR_INK       RGB15(0, 0, 0)      // Black: text outline and text on the accent color
#define COLOR_OFF       RGB15(17, 17, 17)   // Grey: disabled options
#define COLOR_EMPTY     RGB15(6, 6, 6)      // Empty part of the progress bar

// Layout (screen is 240x160). Rows are ROW_H pixels, text is drawn 2 pixels below the row top.
#define MARGIN              8
#define ROW_H               12
#define BAR_PADDING         10
#define FOOTER_LINE_Y       145
#define FOOTER_Y            150

// Start screen
#define START_TITLE_Y       34      // Box of 2 lines of big text
#define START_SONGS_Y       72
#define START_OPTION_Y      94

// Song list
#define HEADER_Y            6
#define HEADER_LINE_Y       17
#define LIST_Y              21
#define LIST_ROWS           10      // Songs per page
#define LIST_BAR_X          5
#define LIST_BAR_W          222
#define LIST_NUMBER_RIGHT   22      // Track numbers are right aligned here
#define LIST_TITLE_X        28
#define LIST_TITLE_RIGHT    212     // Titles are cut (or scroll) here, leaving room for the play icon
#define LIST_ICON_GAP       4       // Play/pause icon after the current song title
#define LIST_ARROW_X        230

// Scrolling texts that don't fit (marquee)
#define MARQUEE_PAUSE       90      // Frames still at the beginning (~1.5 s)
#define MARQUEE_SPEED       2       // Frames per pixel (~30 pixels per second)
#define MARQUEE_GAP         40      // Pixels between the end of the text and its copy

// Player
#define PLAYER_TITLE_Y      26      // Box of 2 lines of big text
#define PLAYER_POSITION_Y   66
#define PROGRESS_Y          84
#define PROGRESS_X          46
#define PROGRESS_W          148
#define PROGRESS_H          7
#define BUTTONS_Y           108
#define BUTTONS_LABEL_Y     129
#define BUTTON_SPACING      56
#define BADGE_W             26
#define BADGE_H             20

typedef enum
{
    SCREEN_START,       // "Escuchar album"
    SCREEN_SONG_LIST,   // Song selection
    SCREEN_PLAYER,      // Only the playing song, its time and the loop icons
} Screen;

typedef struct
{
    Screen Current;
    int    Cursor;        // Song selected in the list
    int    Song;          // Song loaded in the player, NO_SONG if none
    bool   Paused;        // Song is loaded but stopped (can be resumed)
    u32    Frames;        // Frames the current song has been playing
    bool   LoopSong;      // R: repeat the current song (never on with LoopAlbum)
    bool   LoopAlbum;     // L: go back to the first song after the last one (never on with LoopSong)
    u32    MarqueeTicks;  // Frames since the scrolling texts started
    int    MarqueeTitle;  // Scroll of the title of the screen (album or song), in pixels
    int    MarqueeRow;    // Scroll of the selected song in the list, in pixels
    // Sizes of the scrolling texts, measured when they start (see ResetMarquees)
    int    TitleWidth, TitleBox;
    int    RowWidth,   RowBox;
} PlayerState;

// What has to be redrawn at the end of the frame
enum
{
    REDRAW_NONE          = 0,
    REDRAW_SCREEN        = 1 << 0,   // Whole screen (background + everything)
    REDRAW_LIST          = 1 << 1,   // Song list header and rows
    REDRAW_TIME          = 1 << 2,   // Player time and progress bar
    REDRAW_BUTTONS       = 1 << 3,   // Loop icons (and the player play/pause icon)
    REDRAW_MARQUEE_TITLE = 1 << 4,   // Scrolling title of the screen
    REDRAW_MARQUEE_ROW   = 1 << 5,   // Scrolling title of the selected song
};

//---------------------------------------------------------------------------------
// System
//---------------------------------------------------------------------------------

// Frames since the start, counted in the VBlank interrupt. The main loop uses it
// to know how many frames really passed: a frame that takes longer than 1/60 s
// (a full redraw) doesn't slow down the song time or the scrolling texts.
static volatile u32 VBlankCount = 0;

static void VBlankHandler(void)
{
    VBlankCount++;
    AAS_DoWork();   // Must run at least 50 times per second
}

static void InitSystem(void)
{
    // Faster cartridge access (3/1 wait states and prefetch), what commercial games use
    REG_WAITCNT = WS_STANDARD;

    // Mode 3: 240x160 bitmap, 16 bits per pixel
    REG_DISPCNT = DCNT_MODE3 | DCNT_BG2;

    // Set up the interrupt handlers before starting AAS.
    // irq_add() also enables the interrupt in REG_IE / REG_DISPSTAT.
    irq_init(NULL);
    irq_add(II_TIMER1, AAS_FastTimer1InterruptHandler);
    irq_add(II_VBLANK, VBlankHandler);

    AAS_SetConfig(AAS_CONFIG_MIX_32KHZ, AAS_CONFIG_CHANS_8, AAS_CONFIG_SPATIAL_STEREO, AAS_CONFIG_DYNAMIC_OFF);
}

//---------------------------------------------------------------------------------
// Playback
// The same sample is played on channels 0 and 1 (left and right in spatial stereo).
// Interrupts are disabled while touching both channels so AAS_DoWork() can't mix
// one of them without the other and get them out of sync.
//---------------------------------------------------------------------------------

static u32 SongSeconds(int aSong)
{
    return (u32)(SongEnd[aSong] - SongStart[aSong]) / SONG_FREQUENCY;
}

static void PlaySong(PlayerState *aState, int aSong)
{
    u16 Ime = REG_IME;
    REG_IME = 0;
    AAS_SFX_Play(0, SONG_VOLUME, SONG_FREQUENCY, SongStart[aSong], SongEnd[aSong], AAS_NULL);
    AAS_SFX_Play(1, SONG_VOLUME, SONG_FREQUENCY, SongStart[aSong], SongEnd[aSong], AAS_NULL);
    REG_IME = Ime;

    aState->Song   = aSong;
    aState->Paused = false;
    aState->Frames = 0;
}

static void PauseSong(PlayerState *aState)
{
    if (aState->Song == NO_SONG || aState->Paused)
        return;

    u16 Ime = REG_IME;
    REG_IME = 0;
    AAS_SFX_Stop(0);
    AAS_SFX_Stop(1);
    REG_IME = Ime;

    aState->Paused = true;
}

static void ResumeSong(PlayerState *aState)
{
    u16 Ime = REG_IME;
    REG_IME = 0;
    int Error = AAS_SFX_Resume(0);
    if (Error == AAS_OK)
        Error = AAS_SFX_Resume(1);
    REG_IME = Ime;

    if (Error == AAS_OK)
        aState->Paused = false;
    else
        PlaySong(aState, aState->Song);   // Couldn't resume: start it again
}

static void StopSong(PlayerState *aState)
{
    u16 Ime = REG_IME;
    REG_IME = 0;
    AAS_SFX_Stop(0);
    AAS_SFX_Stop(1);
    REG_IME = Ime;

    aState->Song   = NO_SONG;
    aState->Paused = false;
    aState->Frames = 0;
}

// Called every frame with the frames passed since the last call: counts the
// elapsed time and handles the end of the song. Returns what has to be redrawn.
static int UpdatePlayback(PlayerState *aState, u32 aFrames)
{
    if (aState->Song == NO_SONG || aState->Paused)
        return REDRAW_NONE;

    if (AAS_SFX_IsActive(0))
    {
        u32 Seconds = FRAMES_TO_SECONDS(aState->Frames);
        aState->Frames += aFrames;
        return (FRAMES_TO_SECONDS(aState->Frames) != Seconds) ? REDRAW_TIME : REDRAW_NONE;
    }

    // The song finished
    int Next = aState->Song + 1;
    if (aState->LoopSong)
        Next = aState->Song;
    else if (Next >= SONGNUMBER && aState->LoopAlbum)
        Next = 0;

    // The list cursor follows the song only if it was on it, so it doesn't jump
    // while the user is choosing another song
    bool CursorFollows = (aState->Cursor == aState->Song);

    if (Next < SONGNUMBER)
    {
        PlaySong(aState, Next);
        if (CursorFollows)
            aState->Cursor = Next;
        return (aState->Current == SCREEN_PLAYER) ? REDRAW_SCREEN : REDRAW_LIST;
    }

    // End of the album: go back to the song list
    StopSong(aState);
    if (CursorFollows)
        aState->Cursor = 0;
    if (aState->Current == SCREEN_PLAYER)
    {
        aState->Current = SCREEN_SONG_LIST;
        return REDRAW_SCREEN;
    }
    return REDRAW_LIST;
}

//---------------------------------------------------------------------------------
// Input
//---------------------------------------------------------------------------------

// The two loops can't be on at the same time: turning one on turns the other off
static void ToggleLoopSong(PlayerState *aState)
{
    aState->LoopSong = !aState->LoopSong;
    if (aState->LoopSong)
        aState->LoopAlbum = false;
}

static void ToggleLoopAlbum(PlayerState *aState)
{
    aState->LoopAlbum = !aState->LoopAlbum;
    if (aState->LoopAlbum)
        aState->LoopSong = false;
}

static int InputStart(PlayerState *aState)
{
    if (key_hit(KEY_A | KEY_START))
    {
        aState->Current = SCREEN_SONG_LIST;
        return REDRAW_SCREEN;
    }
    return REDRAW_NONE;
}

static int InputSongList(PlayerState *aState)
{
    if (key_hit(KEY_A | KEY_START))
    {
        // Selecting the current song just opens the player (resuming it if it was paused),
        // any other song starts from the beginning
        if (aState->Cursor != aState->Song)
            PlaySong(aState, aState->Cursor);
        else if (aState->Paused)
            ResumeSong(aState);

        aState->Current = SCREEN_PLAYER;
        return REDRAW_SCREEN;
    }
    if (key_hit(KEY_B))
    {
        aState->Current = SCREEN_START;
        return REDRAW_SCREEN;
    }
    if (key_hit(KEY_DOWN))
    {
        aState->Cursor = (aState->Cursor + 1) % SONGNUMBER;
        return REDRAW_LIST;
    }
    if (key_hit(KEY_UP))
    {
        aState->Cursor = (aState->Cursor - 1 + SONGNUMBER) % SONGNUMBER;
        return REDRAW_LIST;
    }
    // Same loop buttons as in the player
    if (key_hit(KEY_R))
    {
        ToggleLoopSong(aState);
        return REDRAW_BUTTONS;
    }
    if (key_hit(KEY_L))
    {
        ToggleLoopAlbum(aState);
        return REDRAW_BUTTONS;
    }
    return REDRAW_NONE;
}

static int InputPlayer(PlayerState *aState)
{
    int Redraw = REDRAW_NONE;

    if (key_hit(KEY_B))
    {
        // The song keeps playing in the list
        aState->Cursor  = aState->Song;
        aState->Current = SCREEN_SONG_LIST;
        return REDRAW_SCREEN;
    }
    if (key_hit(KEY_A | KEY_START))
    {
        if (aState->Paused)
            ResumeSong(aState);
        else
            PauseSong(aState);
        Redraw |= REDRAW_BUTTONS;
    }
    if (key_hit(KEY_SELECT))
    {
        // Restart the song from the beginning (and play it, even if it was paused)
        PlaySong(aState, aState->Song);
        Redraw |= REDRAW_TIME | REDRAW_BUTTONS;
    }
    if (key_hit(KEY_R))
    {
        ToggleLoopSong(aState);
        Redraw |= REDRAW_BUTTONS;
    }
    if (key_hit(KEY_L))
    {
        ToggleLoopAlbum(aState);
        Redraw |= REDRAW_BUTTONS;
    }
    return Redraw;
}

static int ProcessInput(PlayerState *aState)
{
    key_poll();

    switch (aState->Current)
    {
        case SCREEN_START:      return InputStart(aState);
        case SCREEN_SONG_LIST:  return InputSongList(aState);
        case SCREEN_PLAYER:     return InputPlayer(aState);
    }
    return REDRAW_NONE;
}

//---------------------------------------------------------------------------------
// Drawing
//---------------------------------------------------------------------------------

// Writes "MM:SS" into aOut (at least 6 chars) and returns the end of the string
static char *FormatTime(char *aOut, u32 aSeconds)
{
    u32 Minutes = aSeconds / 60;
    if (Minutes > 99)
        Minutes = 99;
    aSeconds %= 60;

    *aOut++ = '0' + Minutes / 10;
    *aOut++ = '0' + Minutes % 10;
    *aOut++ = ':';
    *aOut++ = '0' + aSeconds / 10;
    *aOut++ = '0' + aSeconds % 10;
    *aOut   = '\0';
    return aOut;
}

// Writes a positive number into aOut and returns the end of the string
static char *FormatNumber(char *aOut, int aNumber)
{
    char Digits[8];
    int Count = 0;
    do
    {
        Digits[Count++] = '0' + aNumber % 10;
        aNumber /= 10;
    } while (aNumber > 0 && Count < 8);

    while (Count > 0)
        *aOut++ = Digits[--Count];
    *aOut = '\0';
    return aOut;
}

// "2/6" or "2 / 6"
static void FormatPosition(char *aOut, int aIndex, const char *aSeparator)
{
    aOut = FormatNumber(aOut, aIndex + 1);
    while (*aSeparator)
        *aOut++ = *aSeparator++;
    FormatNumber(aOut, SONGNUMBER);
}

// Outlined text: readable on any background
static int DrawLabel(const char *aText, int aX, int aY, COLOR aColor)
{
    return DrawTextEx(aText, aX, aY, aColor, 1, COLOR_INK);
}

static void DrawLabelCentered(const char *aText, int aY, COLOR aColor)
{
    DrawTextCenteredEx(aText, aY, aColor, 1, COLOR_INK);
}

static void DrawLabelRight(const char *aText, int aRight, int aY, COLOR aColor)
{
    DrawLabel(aText, aRight - TextWidth(aText), aY, aColor);
}

//---------------------------------------------------------------------------------
// Scrolling texts (marquee)
// A text wider than its box stays still for a moment, then scrolls to the left
// one pixel every MARQUEE_SPEED frames, followed by a copy of itself, in a loop.
// The offset only depends on the frames since the screen was drawn, so the full
// redraw and the animation always agree.
//---------------------------------------------------------------------------------

static int MarqueeOffset(u32 aTicks, int aTextWidth, int aBoxWidth)
{
    if (aTextWidth <= aBoxWidth)
        return 0;

    u32 Period = (u32)(aTextWidth + MARQUEE_GAP) * MARQUEE_SPEED;
    u32 Time = aTicks % (MARQUEE_PAUSE + Period);
    return (Time < MARQUEE_PAUSE) ? 0 : (int)((Time - MARQUEE_PAUSE) / MARQUEE_SPEED);
}

// Draws aText in the columns aX0..aX1-1: aligned as asked if it fits, scrolled by aOffset if not
static void DrawMarquee(const char *aText, int aX0, int aX1, int aY, COLOR aColor, int aScale, u16 aOutline,
                        int aOffset, bool aCentered)
{
    int Width = TextWidthEx(aText, aScale);
    if (Width <= aX1 - aX0)
    {
        int X = aCentered ? aX0 + (aX1 - aX0 - Width) / 2 : aX0;
        DrawTextEx(aText, X, aY, aColor, aScale, aOutline);
        return;
    }

    // The outline goes 1 pixel outside the box
    SetTextClip(aX0 - 1, aX1 + 1);
    int X = aX0 - aOffset;
    DrawTextEx(aText, X, aY, aColor, aScale, aOutline);
    if (X + Width + MARQUEE_GAP < aX1)
        DrawTextEx(aText, X + Width + MARQUEE_GAP, aY, aColor, aScale, aOutline);
    ResetTextClip();
}

//---------------------------------------------------------------------------------
// Big titles (2x)
//---------------------------------------------------------------------------------

#define TITLE_X0            MARGIN
#define TITLE_X1            (SCREEN_WIDTH - MARGIN)
#define TITLE_MAX_WIDTH     (TITLE_X1 - TITLE_X0)
#define TITLE_LINE_H        (2 * FONT_CELL_H + 2)
#define TITLE_BAND_H        (2 * FONT_CELL_H + 2)   // One line of big text with its outline

typedef enum
{
    TITLE_ONE_LINE,     // Fits on one line
    TITLE_TWO_LINES,    // Split at a space in two lines that fit
    TITLE_SCROLL,       // One scrolling line
} TitleLayout;

// Finds how to show a big title. For TITLE_TWO_LINES, *aSplit is the index of the space.
static TitleLayout GetTitleLayout(const char *aText, bool aAllowSplit, int *aSplit)
{
    if (TextWidthEx(aText, 2) <= TITLE_MAX_WIDTH)
        return TITLE_ONE_LINE;
    if (!aAllowSplit)
        return TITLE_SCROLL;

    // Try every space, keep the split with the most balanced lines
    char Line1[64];
    int BestSplit = -1, BestWidth = TITLE_MAX_WIDTH + 1;
    for (int Index = 0; aText[Index] && Index < (int)sizeof(Line1); Index++)
    {
        if (aText[Index] != ' ')
            continue;

        memcpy(Line1, aText, Index);
        Line1[Index] = '\0';
        int Width = MAX(TextWidthEx(Line1, 2), TextWidthEx(aText + Index + 1, 2));
        if (Width < BestWidth)
        {
            BestWidth = Width;
            BestSplit = Index;
        }
    }

    *aSplit = BestSplit;
    return (BestSplit >= 0) ? TITLE_TWO_LINES : TITLE_SCROLL;
}

// Y of the single line (one line or scrolling) inside a title box starting at aBoxY
static int TitleLineY(int aBoxY)
{
    return aBoxY + TITLE_LINE_H / 2;
}

// Big title in a box of 2 lines starting at aY
static void DrawTitleBox(const char *aText, int aY, bool aAllowSplit, int aOffset)
{
    int Split = -1;
    TitleLayout Layout = GetTitleLayout(aText, aAllowSplit, &Split);

    if (Layout != TITLE_TWO_LINES)
    {
        DrawMarquee(aText, TITLE_X0, TITLE_X1, TitleLineY(aY), COLOR_TEXT, 2, COLOR_INK, aOffset, true);
        return;
    }

    char Line1[64];
    memcpy(Line1, aText, Split);
    Line1[Split] = '\0';
    DrawTextCenteredEx(Line1, aY, COLOR_TEXT, 2, COLOR_INK);
    DrawTextCenteredEx(aText + Split + 1, aY + TITLE_LINE_H, COLOR_TEXT, 2, COLOR_INK);
}

// Icon, 2x, centered on aCenterX. Active icons go on an accent badge.
static void DrawBigIcon(const char *aIcon, int aCenterX, int aY, bool aActive, bool aToggle)
{
    int Width = TextWidthEx(aIcon, 2) - 2 * FONT_LETTER_SPACING;
    int X = aCenterX - Width / 2;

    if (aToggle && aActive)
    {
        FillRect(aCenterX - BADGE_W / 2, aY - 3, BADGE_W, BADGE_H, COLOR_ACCENT);
        DrawTextEx(aIcon, X, aY, COLOR_INK, 2, NO_OUTLINE);
    }
    else
    {
        DrawTextEx(aIcon, X, aY, aToggle ? COLOR_OFF : COLOR_TEXT, 2, COLOR_INK);
    }
}

//---------------------------------------------------------------------------------
// Start screen
//---------------------------------------------------------------------------------

static void DrawStart(const PlayerState *aState)
{
    char Text[24];

    DrawTitleBox(AlbumTitle, START_TITLE_Y, false, aState->MarqueeTitle);

    FormatNumber(Text, SONGNUMBER);
    char *End = Text;
    while (*End) End++;
    const char *Songs = (SONGNUMBER == 1) ? " CANCION" : " CANCIONES";
    while ((*End++ = *Songs++)) {}
    DrawLabelCentered(Text, START_SONGS_Y, COLOR_SOFT);

    // The only option, always selected
    const char *Option = "ESCUCHAR ALBUM";
    int Width = TextWidth(Option) + 2 * BAR_PADDING;
    FillRect((SCREEN_WIDTH - Width) / 2, START_OPTION_Y, Width, ROW_H + 3, COLOR_ACCENT);
    DrawTextCentered(Option, START_OPTION_Y + 4, COLOR_INK);

    DrawLabelCentered("A  ENTRAR", FOOTER_Y, COLOR_SOFT);
}

//---------------------------------------------------------------------------------
// Song list
//---------------------------------------------------------------------------------

static int ListFirstVisible(const PlayerState *aState)
{
    return (aState->Cursor / LIST_ROWS) * LIST_ROWS;
}

static int ListRowY(const PlayerState *aState, int aIndex)
{
    return LIST_Y + (aIndex - ListFirstVisible(aState)) * ROW_H;
}

// The album title uses the header width left by the position ("2/6")
static int HeaderTitleRight(const char *aPosition)
{
    return SCREEN_WIDTH - MARGIN - TextWidth(aPosition) - 8;
}

// What is on screen in the song list, so only the parts that change are redrawn.
// Drawing a row costs a lot more than comparing it.
typedef struct
{
    int Index;      // Song (First + row, also for the empty rows below the last song)
    int Offset;     // Scroll of the title (only the selected row scrolls)
    u8  Flags;      // ROW_*
} ListRowState;

enum { ROW_SELECTED = 1 << 0, ROW_CURRENT = 1 << 1, ROW_PAUSED = 1 << 2 };

static struct
{
    int          HeaderCursor;
    int          HeaderOffset;
    ListRowState Rows[LIST_ROWS];
} ListDrawn;

// Forces the next DrawListHeader() and DrawListRows() to draw everything
static void ForgetListDrawn(void)
{
    ListDrawn.HeaderCursor = NO_SONG;
    for (int Row = 0; Row < LIST_ROWS; Row++)
        ListDrawn.Rows[Row].Index = NO_SONG;
}

static void DrawListHeader(const PlayerState *aState)
{
    if (ListDrawn.HeaderCursor == aState->Cursor && ListDrawn.HeaderOffset == aState->MarqueeTitle)
        return;
    ListDrawn.HeaderCursor = aState->Cursor;
    ListDrawn.HeaderOffset = aState->MarqueeTitle;

    char Position[16];
    FormatPosition(Position, aState->Cursor, "/");

    BeginOffscreen(HEADER_Y - 2, ROW_H);
    DrawMarquee(AlbumTitle, MARGIN, HeaderTitleRight(Position), HEADER_Y, COLOR_TEXT, 1, COLOR_INK,
                aState->MarqueeTitle, false);
    DrawLabelRight(Position, SCREEN_WIDTH - MARGIN, HEADER_Y, COLOR_SOFT);
    EndOffscreen();
}

// Only the selected song scrolls, the others are cut at the end of the row
static void DrawListRow(const PlayerState *aState, int aIndex)
{
    bool Selected = (aIndex == aState->Cursor);
    bool Current  = (aIndex == aState->Song);
    int  Y = ListRowY(aState, aIndex);
    int  Offset = Selected ? aState->MarqueeRow : 0;
    char Number[8];
    FormatNumber(Number, aIndex + 1);

    COLOR Color, NumberColor;
    u16 Outline;
    if (Selected)
    {
        // Accent bar with black text
        FillRect(LIST_BAR_X, Y, LIST_BAR_W, ROW_H - 1, COLOR_ACCENT);
        Color = NumberColor = COLOR_INK;
        Outline = NO_OUTLINE;
    }
    else
    {
        Color = Current ? COLOR_ACCENT : COLOR_TEXT;
        NumberColor = COLOR_SOFT;
        Outline = COLOR_INK;
    }

    DrawTextEx(Number, LIST_NUMBER_RIGHT - TextWidth(Number), Y + 2, NumberColor, 1, Outline);
    DrawMarquee(SongTitle[aIndex], LIST_TITLE_X, LIST_TITLE_RIGHT, Y + 2, Color, 1, Outline, Offset, false);

    if (Current)
    {
        // After the title, or at the end of the title space if it's too long
        int X = MIN(LIST_TITLE_X + TextWidth(SongTitle[aIndex]), LIST_TITLE_RIGHT) + LIST_ICON_GAP;
        DrawTextEx(aState->Paused ? FONT_ICON_PAUSE : FONT_ICON_PLAY, X, Y + 2, Color, 1, Outline);
    }
}

// Redraws the rows that changed since they were drawn
static void DrawListRows(const PlayerState *aState)
{
    int First = ListFirstVisible(aState);

    for (int Row = 0; Row < LIST_ROWS; Row++)
    {
        int Index = First + Row;
        int Y = LIST_Y + Row * ROW_H;

        ListRowState Now = { Index, 0, 0 };
        if (Index == aState->Cursor)
        {
            Now.Flags |= ROW_SELECTED;
            Now.Offset = aState->MarqueeRow;
        }
        if (Index == aState->Song)
            Now.Flags |= ROW_CURRENT | (aState->Paused ? ROW_PAUSED : 0);

        ListRowState *Drawn = &ListDrawn.Rows[Row];
        if (Drawn->Index == Now.Index && Drawn->Offset == Now.Offset && Drawn->Flags == Now.Flags)
            continue;
        *Drawn = Now;

        BeginOffscreen(Y, ROW_H);
        if (Index < SONGNUMBER)
            DrawListRow(aState, Index);

        // Arrows when there are more pages above or below
        if (Row == 0 && First > 0)
            DrawLabel(FONT_ICON_UP, LIST_ARROW_X, Y + 2, COLOR_TEXT);
        if (Row == LIST_ROWS - 1 && First + LIST_ROWS < SONGNUMBER)
            DrawLabel(FONT_ICON_DOWN, LIST_ARROW_X, Y + 2, COLOR_TEXT);
        EndOffscreen();
    }
}

// Buttons and loop state (L album loop, R song loop), below the footer line
static void DrawListFooter(const PlayerState *aState)
{
    BeginOffscreen(FOOTER_LINE_Y + 1, SCREEN_HEIGHT - FOOTER_LINE_Y - 1);

    DrawLabel("A PLAY   B ATRAS", MARGIN, FOOTER_Y, COLOR_SOFT);

    int X = SCREEN_WIDTH - MARGIN - TextWidth(FONT_ICON_SONG_LOOP);
    DrawLabel(FONT_ICON_SONG_LOOP, X, FOOTER_Y - 1, aState->LoopSong ? COLOR_ACCENT : COLOR_OFF);
    X -= TextWidth("R") + 2;
    DrawLabel("R", X, FOOTER_Y, COLOR_SOFT);
    X -= TextWidth(FONT_ICON_ALBUM_LOOP) + 6;
    DrawLabel(FONT_ICON_ALBUM_LOOP, X, FOOTER_Y - 1, aState->LoopAlbum ? COLOR_ACCENT : COLOR_OFF);
    X -= TextWidth("L") + 2;
    DrawLabel("L", X, FOOTER_Y, COLOR_SOFT);

    EndOffscreen();
}

static void DrawSongList(const PlayerState *aState)
{
    ForgetListDrawn();
    DrawListHeader(aState);
    FillRect(MARGIN, HEADER_LINE_Y, SCREEN_WIDTH - 2 * MARGIN, 1, COLOR_SOFT);
    DrawListRows(aState);
    FillRect(MARGIN, FOOTER_LINE_Y, SCREEN_WIDTH - 2 * MARGIN, 1, COLOR_SOFT);
    DrawListFooter(aState);
}

//---------------------------------------------------------------------------------
// Player
//---------------------------------------------------------------------------------

// "01:23 [=====-----] 03:45"
static void DrawPlayerProgress(const PlayerState *aState)
{
    char Text[8];
    u32 Elapsed = FRAMES_TO_SECONDS(aState->Frames);
    u32 Total   = SongSeconds(aState->Song);
    if (Elapsed > Total)
        Elapsed = Total;

    BeginOffscreen(PROGRESS_Y - 2, ROW_H);

    FormatTime(Text, Elapsed);
    DrawLabel(Text, MARGIN, PROGRESS_Y, COLOR_TEXT);
    FormatTime(Text, Total);
    DrawLabelRight(Text, SCREEN_WIDTH - MARGIN, PROGRESS_Y, COLOR_TEXT);

    // Bar with a black border
    int Filled = Total ? (int)(Elapsed * (PROGRESS_W - 2) / Total) : 0;
    FillRect(PROGRESS_X, PROGRESS_Y - 1, PROGRESS_W, PROGRESS_H, COLOR_INK);
    FillRect(PROGRESS_X + 1, PROGRESS_Y, PROGRESS_W - 2, PROGRESS_H - 2, COLOR_EMPTY);
    FillRect(PROGRESS_X + 1, PROGRESS_Y, Filled, PROGRESS_H - 2, COLOR_ACCENT);

    EndOffscreen();
}

// Play/pause, album loop and song loop, with their button under each one
static void DrawPlayerButtons(const PlayerState *aState)
{
    static const int CenterX[3] = { SCREEN_WIDTH / 2 - BUTTON_SPACING, SCREEN_WIDTH / 2, SCREEN_WIDTH / 2 + BUTTON_SPACING };
    static const char *const Buttons[3] = { "A", "L", "R" };

    BeginOffscreen(BUTTONS_Y - 4, BADGE_H + ROW_H + 4);

    DrawBigIcon(aState->Paused ? FONT_ICON_PLAY : FONT_ICON_PAUSE, CenterX[0], BUTTONS_Y, false, false);
    DrawBigIcon(FONT_ICON_ALBUM_LOOP, CenterX[1], BUTTONS_Y, aState->LoopAlbum, true);
    DrawBigIcon(FONT_ICON_SONG_LOOP,  CenterX[2], BUTTONS_Y, aState->LoopSong,  true);

    for (int Index = 0; Index < 3; Index++)
        DrawLabel(Buttons[Index], CenterX[Index] - TextWidth(Buttons[Index]) / 2, BUTTONS_LABEL_Y, COLOR_SOFT);

    EndOffscreen();
}

static void DrawPlayer(const PlayerState *aState)
{
    char Position[16];
    FormatPosition(Position, aState->Song, " / ");

    DrawTitleBox(SongTitle[aState->Song], PLAYER_TITLE_Y, true, aState->MarqueeTitle);
    DrawLabelCentered(Position, PLAYER_POSITION_Y, COLOR_SOFT);
    DrawPlayerProgress(aState);
    DrawPlayerButtons(aState);
    DrawLabelCentered("SELECT REINICIAR    B LISTA", FOOTER_Y, COLOR_SOFT);
}

//---------------------------------------------------------------------------------

// Redraws only the band of a big scrolling title
static void DrawScrollingTitle(const char *aText, int aBoxY, int aOffset)
{
    int Y = TitleLineY(aBoxY);
    BeginOffscreen(Y - 1, TITLE_BAND_H);
    DrawMarquee(aText, TITLE_X0, TITLE_X1, Y, COLOR_TEXT, 2, COLOR_INK, aOffset, true);
    EndOffscreen();
}

// Called every frame with the frames passed: advances the scrolling texts.
// Returns what has to be redrawn.
static int UpdateMarquees(PlayerState *aState, u32 aFrames)
{
    aState->MarqueeTicks += aFrames;

    int Title = MarqueeOffset(aState->MarqueeTicks, aState->TitleWidth, aState->TitleBox);
    int Row   = MarqueeOffset(aState->MarqueeTicks, aState->RowWidth,   aState->RowBox);

    int Redraw = REDRAW_NONE;
    if (Title != aState->MarqueeTitle)
    {
        aState->MarqueeTitle = Title;
        Redraw |= REDRAW_MARQUEE_TITLE;
    }
    if (Row != aState->MarqueeRow)
    {
        aState->MarqueeRow = Row;
        Redraw |= REDRAW_MARQUEE_ROW;
    }
    return Redraw;
}

// The scrolling texts start again from the beginning. Measures them here, once,
// instead of every frame (a width of 0 never scrolls).
static void ResetMarquees(PlayerState *aState)
{
    aState->MarqueeTicks = 0;
    aState->MarqueeTitle = 0;
    aState->MarqueeRow   = 0;
    aState->TitleWidth = aState->TitleBox = 0;
    aState->RowWidth   = aState->RowBox   = 0;

    switch (aState->Current)
    {
        case SCREEN_START:
            aState->TitleWidth = TextWidthEx(AlbumTitle, 2);
            aState->TitleBox   = TITLE_MAX_WIDTH;
            break;

        case SCREEN_SONG_LIST:
        {
            char Position[16];
            FormatPosition(Position, aState->Cursor, "/");
            aState->TitleWidth = TextWidth(AlbumTitle);
            aState->TitleBox   = HeaderTitleRight(Position) - MARGIN;
            aState->RowWidth   = TextWidth(SongTitle[aState->Cursor]);
            aState->RowBox     = LIST_TITLE_RIGHT - LIST_TITLE_X;
            break;
        }

        case SCREEN_PLAYER:
        {
            // Only a title that doesn't fit in two lines scrolls
            int Split;
            const char *Title = SongTitle[aState->Song];
            if (GetTitleLayout(Title, true, &Split) == TITLE_SCROLL)
            {
                aState->TitleWidth = TextWidthEx(Title, 2);
                aState->TitleBox   = TITLE_MAX_WIDTH;
            }
            break;
        }
    }
}

static void Redraw(const PlayerState *aState, int aRedraw)
{
    if (aRedraw & REDRAW_SCREEN)
    {
        // Darker background so the text stands out (BACKGROUND_75 shows more of the image)
        SetBackgroundDim(BACKGROUND_50);
        DrawBackground();
        switch (aState->Current)
        {
            case SCREEN_START:      DrawStart(aState);      break;
            case SCREEN_SONG_LIST:  DrawSongList(aState);   break;
            case SCREEN_PLAYER:     DrawPlayer(aState);     break;
        }
        return;
    }

    switch (aState->Current)
    {
        case SCREEN_START:
            if (aRedraw & REDRAW_MARQUEE_TITLE)
                DrawScrollingTitle(AlbumTitle, START_TITLE_Y, aState->MarqueeTitle);
            break;

        case SCREEN_SONG_LIST:
            if (aRedraw & REDRAW_BUTTONS)
                DrawListFooter(aState);
            // Both only draw what changed
            if (aRedraw & (REDRAW_LIST | REDRAW_MARQUEE_TITLE))
                DrawListHeader(aState);
            if (aRedraw & (REDRAW_LIST | REDRAW_MARQUEE_ROW))
                DrawListRows(aState);
            break;

        case SCREEN_PLAYER:
            if (aRedraw & REDRAW_TIME)
                DrawPlayerProgress(aState);
            if (aRedraw & REDRAW_BUTTONS)
                DrawPlayerButtons(aState);
            if (aRedraw & REDRAW_MARQUEE_TITLE)
                DrawScrollingTitle(SongTitle[aState->Song], PLAYER_TITLE_Y, aState->MarqueeTitle);
            break;
    }
}

//---------------------------------------------------------------------------------

int main(void)
{
    InitSystem();
    InitAlbum();
    InitRender();

    PlayerState State =
    {
        .Current   = SCREEN_START,
        .Cursor    = 0,
        .Song      = NO_SONG,
        .Paused    = false,
        .Frames    = 0,
        .LoopSong  = false,
        .LoopAlbum = false,
    };
    ResetMarquees(&State);
    Redraw(&State, REDRAW_SCREEN);

    u32 LastVBlank = VBlankCount;
    while (1)
    {
        VBlankIntrWait();

        // Usually 1, more if the last frame took longer
        u32 Now = VBlankCount;
        u32 Frames = Now - LastVBlank;
        LastVBlank = Now;

        Screen OldScreen = State.Current;
        int    OldCursor = State.Cursor;
        int    OldSong   = State.Song;

        int Changes = ProcessInput(&State);
        Changes |= UpdatePlayback(&State, Frames);

        // Scrolling texts start again when their text changes: another screen,
        // another selected song, or another song in the player
        if ((Changes & REDRAW_SCREEN) || State.Current != OldScreen || State.Cursor != OldCursor
            || (State.Current == SCREEN_PLAYER && State.Song != OldSong))
            ResetMarquees(&State);
        Changes |= UpdateMarquees(&State, Frames);

        // Only redraw when something changed
        if (Changes)
            Redraw(&State, Changes);
    }

    return 0;
}
