# Game Boy Advance Music

A personal project: a generic music player for the Game Boy Advance. Put your own album in it, compile, and you get a `.gba` file that runs on emulators and on real hardware.

It is built with the [Tonc](https://github.com/gbadev-org/libtonc) library and the Apex Audio System (AAS). The code is kept simple so anyone can compile it with their own music.

## Features

- Start screen with the album title and the option **Escuchar album** (Listen to the album).
- Song list to pick the song you want to listen to, with pages if the album doesn't fit on one screen.
- Player screen with the song name, a play/pause icon, the elapsed / total time and the loop icons.
- Pause, resume and restart the song from the player.
- The music keeps playing while you browse the song list.
- When a song ends, the next one starts automatically.
- Song loop and album loop (only one of them at a time).
- Custom background image and custom bitmap font (with icons).
- Songs in any common audio format, converted by `make`, which only converts them again when they change.

## Controls

| Screen      | Button        | Action                                                        |
|-------------|---------------|---------------------------------------------------------------|
| Start       | A / Start     | Open the song list                                            |
| Song list   | Up / Down     | Move the cursor (the list changes page at the ends)           |
| Song list   | A / Start     | Play the selected song (if it's the current one, open the player and resume it if paused) |
| Song list   | B             | Back to the start screen                                      |
| Song list   | R             | Toggle song loop (repeat the current song); turns album loop off |
| Song list   | L             | Toggle album loop (play the first song after the last one); turns song loop off |
| Player      | A / Start     | Pause / resume                                                |
| Player      | Select        | Restart the song from the beginning                           |
| Player      | B             | Go back to the song list (the song keeps playing)             |
| Player      | R             | Toggle song loop (repeat the current song); turns album loop off |
| Player      | L             | Toggle album loop (play the first song after the last one); turns song loop off |

### Screens

The background is drawn at 50% brightness and all the texts have a black outline, so they are readable on any image. The accent color (yellow) marks the selection, the current song and the enabled options.

```
 SONG LIST                               PLAYER
+--------------------------------+      +--------------------------------+
| FOTOCOPIA                  2/6 |      |        FOTO DE UN              |  <- title 2x,
| ------------------------------ |      |         CABALLO                |     2 lines if needed
|  1 DISFORIA                    |      |          2 / 6                 |
| ##2 FOTO DE UN CABALLO#######  |      | 01:23 [#######-------] 03:39   |  <- progress bar
|  4 CAPTCHA >                   |      |                                |
|  5 PARKING TANATORIO           |      |   ||      [loop]    [loop1]    |  <- 2x icons, yellow
|  6 POSTURA                     |      |   A         L          R       |     badge when enabled
| ------------------------------ |      |                                |
| A PLAY   B ATRAS  L loop R loop1|      |  SELECT REINICIAR    B LISTA   |
+--------------------------------+      +--------------------------------+
```

- **Song list**: the selected song is on a yellow bar. The current song is yellow, with a play or pause icon after its title. The header shows the cursor position and the footer the buttons and the loop state, which L and R toggle here too. Up to 10 songs per page; arrows on the right mean there are more songs on the previous or next page.
- **Player**: the title is shown big, in two lines if it doesn't fit in one. The first big icon is what A does (pause while playing, play while paused). The loop icons are on a yellow badge when enabled and grey when disabled.
- **Long texts**: texts that don't fit (the album title, the selected song in the list and the song title in the player) stay still for a moment and then scroll to the left in a loop. The other long songs in the list are cut at the end of the row. The speed, the pause and the gap are the `MARQUEE_*` values in `source/main.c`.

When the last song ends and the album loop is off, playback stops and you go back to the song list.

## Requirements

- [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the GBA packages (devkitARM, libtonc, grit). The AAS library and the `conv2aas` converter are already included in this repository.
- [Python 3](https://www.python.org/).
- [ffmpeg](https://ffmpeg.org/) (`winget install ffmpeg`), to convert the songs and the cover.

## How to create your own .gba file

1. Put the songs and the cover image in the `Album` folder.
2. Open the devkitPro MSYS2 shell, go to the project folder and run:

   ```
   make TITLE="My album"
   ```

That's all: you get `GBA-Music.gba`. To change the album, replace the files of the `Album` folder and run `make` again.

### The Album folder

- **Songs**: mp3, flac, wav, ogg, opus, m4a, aac, wma or aiff.
- **Cover**: jpg, png, webp... It's used as the background, whole (nothing is cut): as big as it fits in the 240x160 screen, with a blurred copy of itself filling the rest. A square cover is 160x160 in the middle.

Name the songs with their track number first, then the title:

```
<NN> - <Song name>.<extension>

01 - Intro.mp3
02 - My song.flac
03 - Another song.wav
```

- `NN`: the track number. It sets the order, so use two digits (`01`, `02`... `10`, `11`).
- The separator after the number can be ` - `, `. `, `_` or a space. The number and the separator are removed from the title shown on screen.

If the songs have tags, they are used:

- **Song order**: the track number tags (and disc number), if every song has one. Otherwise, the order of the file names.
- **Song titles**: the title tag. Otherwise, the file name without the track number.
- **Group**: the album artist or artist tag. Otherwise, `GBA Music`.
- **Album title**: the album tag. Otherwise, the group name.
- **Cover**: the image named `cover`, `folder`, `front`, `portada`, `caratula`, `album` or `artwork`, otherwise the first image in alphabetical order. If there is no image, the cover embedded in the songs is used. If there is no cover at all, a plain dark background is used.

Accents and symbols are converted to ASCII, because the font only has ASCII characters (`Canción` -> `Cancion`).

### Album title and group

`TITLE` sets the album title (start screen and song list header) and `GROUP` the group name. Both are optional: without them, the tags are used.

```
make TITLE="My album" GROUP="My group"
```

They only apply to that build: a later `make` without them goes back to the tags. To keep them, write them at the top of the `Makefile`:

```
TITLE		?= My album
GROUP		?= My group
```

### What make does

1. Converts the `Album` folder with ffmpeg (`Scripts/ImportAlbum.py`): the songs into `.raw` files in `AAS_Data` (mono, 8000 Hz, signed 8-bit) and the cover into `graphics/background.png`. Only new or changed songs are converted; a song that only changes its position is renamed.
2. Creates `source/Album.h` with the song list (`Scripts/Album2GBA.py`).
3. Converts the songs with `conv2aas` and the images with grit, only when they change.
4. Builds `GBA-Music.gba`.

`make clean` deletes the generated files.

`make` finds Python and ffmpeg in the PATH or in the default Windows install folders (ffmpeg installed with winget, scoop or chocolatey). If it can't find them, use `make PYTHON=/path/to/python` or `make FFMPEG=/path/to/ffmpeg`.

> **Note:** `AAS_Data` is generated from the `Album` folder: its `.raw` files that don't come from the `Album` folder are **deleted**. If the `Album` folder has no songs, `make` uses the `.raw` files already in `AAS_Data` (named `<Group>_<NN>_<Song_name>.raw`).

### Size limits

A GBA cartridge holds up to 32 MB. At 8000 Hz and 8 bits, every second of music takes 8000 bytes. That means an album can last a bit less than **70 minutes**, because the program and the images also take some space.

An album can have up to 99 songs. The list is split into pages of 10 songs.

## Customizing

### Font

The font is the image `graphics/font.png`. Edit it with any pixel art editor (Aseprite, LibreSprite, GIMP...). grit converts it when you run `make`.

- It's a grid of 16x7 cells of 8x8 pixels (128x56 pixels).
- The first 6 rows are the ASCII characters from 32 (space) to 127, in order, left to right and top to bottom.
- The last row holds icons, starting at character code `0x80`. Their macros are in `source/Render.h` and can be used inside any string, for example `"LOOP " FONT_ICON_SONG_LOOP`:

  | Code   | Macro                   | Icon                             |
  |--------|-------------------------|----------------------------------|
  | `0x80` | `FONT_ICON_SONG_LOOP`   | Song loop                        |
  | `0x81` | `FONT_ICON_ALBUM_LOOP`  | Album loop                       |
  | `0x82` | `FONT_ICON_PLAY`        | Playing                          |
  | `0x83` | `FONT_ICON_PAUSE`       | Paused                           |
  | `0x84` | `FONT_ICON_UP`          | More songs on the previous page  |
  | `0x85` | `FONT_ICON_DOWN`        | More songs on the next page      |

- It must be an indexed (paletted) PNG. Color index 0 is transparent, any other index is drawn with the text color.
- Glyphs can be any width up to 8 pixels. Their width is measured automatically, so the font is proportional.
- Empty cells are characters that don't exist. Lowercase letters fall back to the uppercase ones.
- If you want a different cell or sheet size, change the `FONT_*` values in `source/Render.h`.

### Colors and layout

Defined at the top of `source/main.c`:

- Colors: `COLOR_TEXT`, `COLOR_SOFT` (secondary text), `COLOR_ACCENT` (selection, current song, enabled options), `COLOR_INK` (outline and text on the accent), `COLOR_OFF` (disabled options) and `COLOR_EMPTY` (empty part of the progress bar). Change `COLOR_ACCENT` to match your background.
- Layout: margins, rows, list (`LIST_*`), start screen (`START_*`) and player (`PLAYER_*`, `PROGRESS_*`, `BUTTONS_*`) positions.
- Background brightness: `SetBackgroundDim(BACKGROUND_50)` in `Redraw()`. Use `BACKGROUND_75` or `BACKGROUND_FULL` if your image is dark.

`source/Render.h` has the drawing functions: outlined and 2x text (`DrawTextEx`), `FillRect`, and the dimmed background.

### Performance

- The drawing code is in `source/Render.iwram.c`: the `.iwram.c` name makes devkitARM compile it as ARM code in IWRAM, the fast memory of the GBA. The glyphs are kept as bit masks, so the outline is drawn in one pass.
- Only what changes is redrawn: in the song list, moving the cursor redraws 2 rows, not the whole page.
- The song time and the scrolling texts count the real frames (in the VBlank interrupt), so they don't slow down when a frame takes longer.
- The cartridge is read with the fast wait states (`REG_WAITCNT = WS_STANDARD`, like commercial games).

## Project structure

| Path                      | Content                                                     |
|---------------------------|-------------------------------------------------------------|
| `Album/`                  | Your album: the songs and the cover image                   |
| `AAS_Data/`               | The `.raw` songs, generated from `Album/`                   |
| `graphics/`               | `background.png` (generated from the cover), `font.png` and their grit options |
| `source/main.c`           | Screens, input and playback                                 |
| `source/Render.iwram.c`   | Background and text drawing (ARM code in IWRAM, see [Performance](#performance)) |
| `source/Render.h`         | Drawing functions and font settings                         |
| `source/Album.h`          | Album data, generated by `make` (not in git)                |
| `Scripts/ImportAlbum.py`  | Converts the `Album` folder with ffmpeg                     |
| `Scripts/Album2GBA.py`    | Runs `ImportAlbum.py` and generates `source/Album.h`        |
| `Scripts/AlbumNames.py`   | Song name helpers shared by the scripts                     |
| `Makefile`                | Build, with the `TITLE` and `GROUP` options                 |
| `aas/`, `conv2aas`        | Apex Audio System library and converter                     |

## Thanks to

- Tonc, originally by Jasper "cearn" Vijn, maintained by gbadev-org.
- Apex Audio System (AAS) by Apex Designs, and Ties Stuij for keeping it available.
- Fotocopia, for letting me use their music for this project.

## License

GNU General Public License v3.0. See [LICENSE](LICENSE).
