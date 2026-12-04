# Game Boy Advance Music

A personal project: a generic music player for the Game Boy Advance. Put your own album in it, compile, and you get a `.gba` file that runs on emulators and on real hardware.

It is built with the [Tonc](https://github.com/gbadev-org/libtonc) library and the Apex Audio System (AAS). The code is kept simple so anyone can compile it with their own music.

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

## License

GNU General Public License v3.0. See [LICENSE](LICENSE).
