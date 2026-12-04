Put your album here: the songs (mp3, flac, wav, ogg, opus, m4a, aac, wma, aiff)
and the cover image (jpg, png, webp...). Then run, from the project folder:

    make TITLE="Album title"

Song file names
---------------
Name the songs with their track number first, then the title:

    <NN> - <Song name>.<extension>

    01 - Intro.mp3
    02 - My song.flac
    03 - Another song.wav

- NN: the track number. It sets the song order, so use two digits
  (01, 02... 10, 11) to keep the order right.
- The separator after the number can be " - ", ". ", "_" or a space.
  The number and the separator are removed from the title shown on screen.
- Accents and symbols are removed, because the font only has ASCII
  characters ("Cancion" for "Canción", "Dont" for "Don't").

Tags are used when the songs have them:
- Track number: if every song has one, it sets the order instead of the name.
- Title: the song title shown on screen, instead of the file name.
- Artist (or album artist): the group name.
- Album: the album title.

Cover
-----
The image named cover, folder, front, portada, caratula, album or artwork is
used, otherwise the first image in alphabetical order. Without an image, the
cover embedded in the songs is used, and without any cover, a plain background.

The cover is shown whole (nothing is cut), as big as it fits in the 240x160
screen, with a blurred copy of itself filling the rest.

When this folder has songs, the .raw files in AAS_Data that don't come from
here are deleted. See "How to create your own .gba file" in README.md.
