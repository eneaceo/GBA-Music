"""
Shared helpers for the song file names used by Album2GBA.py and ImportAlbum.py.

Song files are named <Group>_<NN>_<Song_name>.raw, where NN is the two digit
track number. conv2aas turns the file name into a C symbol, so names may only
contain the characters A-Z, a-z, 0-9 and '_'.
"""
import re
import unicodedata

# Group: anything (non greedy), track: exactly two digits, title: the rest
SONG_NAME = re.compile(r"^(?P<group>.+?)_(?P<track>\d{2})_(?P<title>.+)$")


# Letters and symbols that removing the accents doesn't turn into ASCII
ASCII_REPLACEMENTS = str.maketrans({
    "ø": "o", "Ø": "O", "æ": "ae", "Æ": "AE", "œ": "oe", "Œ": "OE", "ß": "ss",
    "ð": "d", "Ð": "D", "đ": "d", "Đ": "D", "ł": "l", "Ł": "L", "þ": "th", "Þ": "Th", "ı": "i",
    "‘": "'", "’": "'", "‚": "'", "“": '"', "”": '"', "„": '"', "«": '"', "»": '"',
    "–": "-", "—": "-", "‐": "-", "…": "...", "·": ".", "×": "x", "¡": "!", "¿": "?",
    "\u00a0": " ",   # Non-breaking space
})


def strip_accents(text):
    nfkd = unicodedata.normalize("NFKD", text)
    return "".join(c for c in nfkd if not unicodedata.combining(c))


def to_ascii(text):
    """Text the font can show (ASCII 32-126): 'Groß “Ærø”' -> 'Gross "AEro"'.
    Other characters (Japanese, emoji...) are removed: bytes 0x80 and up are the
    icons of the font."""
    text = strip_accents(text.translate(ASCII_REPLACEMENTS))
    text = "".join(c for c in text if " " <= c <= "~")
    return re.sub(r"\s+", " ", text).strip()


def safe_name(text):
    """Turns any text into a valid C identifier fragment: 'Canción nº 1!' -> 'Cancion_no_1'.
    Can be empty if the text has no Latin letters or digits."""
    text = to_ascii(text)
    text = re.sub(r"['`]", "", text)           # "Adam's" -> "Adams", not "Adam_s"
    text = re.sub(r"[^A-Za-z0-9]+", "_", text)
    return text.strip("_")


def split_song_name(name):
    """Returns (group, track, title) from a song file name without extension.
    group and track are None if the name doesn't follow the <Group>_<NN>_<Title> format."""
    match = SONG_NAME.match(name)
    if not match:
        return None, None, name.replace("_", " ")
    return match["group"], int(match["track"]), match["title"].replace("_", " ")


def song_file_name(group, track, title):
    """<Group>_<NN>_<Song_name>. Names without Latin letters (Japanese...) would be
    empty and break the format, so they get a generic one."""
    group = safe_name(group) or "Album"
    title = safe_name(title) or f"Track_{track:02d}"
    return f"{group}_{track:02d}_{title}"
