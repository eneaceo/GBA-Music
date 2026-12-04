"""
Imports an album from the Album folder: put the songs (mp3, flac, wav, ogg,
m4a...) and the cover image there, and this script converts them with ffmpeg:

- Songs  -> AAS_Data/<Group>_<NN>_<Song_name>.raw (mono, 8000 Hz, signed 8-bit)
- Cover  -> graphics/background.png (240x160: the whole cover over a blurred copy
            of itself, or a plain background if there is no cover)

make runs it automatically (through Album2GBA.py) before every build, but it
can also be run by hand from the root folder of the project:

    py Scripts\\ImportAlbum.py [--group "Group"] [--ffmpeg PATH]

How the album is read:
- Song order: the track (and disc) number tags if every song has one,
  otherwise the alphabetical order of the file names ("01 - Intro.mp3"...).
- Song titles: the title tag, otherwise the file name without the track number.
- Group: the album artist / artist tags, otherwise "GBA Music".
- Album title: the album tag (Album2GBA.py uses it unless --title is given).
- Cover: an image named cover, folder, front, portada... (or any image in the
  folder); if there is none, the cover embedded in the first song that has one.

When the Album folder has songs, it manages the whole AAS_Data folder: the
.raw songs that don't come from the Album folder are deleted. Songs and the
cover are only converted again when their source file changes (the record is
kept in AAS_Data/.album_sources.json).
"""
import argparse
import glob
import json
import os
import re
import shutil
import subprocess
import sys
from collections import Counter

from AlbumNames import song_file_name

ALBUM_FOLDER = "Album"
SONG_FOLDER = "AAS_Data"
BACKGROUND_PATH = os.path.join("graphics", "background.png")
RECORD_PATH = os.path.join(SONG_FOLDER, ".album_sources.json")
RECORD_VERSION = 1

AUDIO_EXTENSIONS = {".mp3", ".flac", ".wav", ".ogg", ".oga", ".opus", ".m4a", ".aac", ".wma", ".aif", ".aiff"}
SAMPLE_RATE = 8000   # Must match SONG_FREQUENCY in source/main.c
IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".bmp", ".gif", ".webp", ".tif", ".tiff"}
COVER_NAMES = ("cover", "folder", "front", "portada", "caratula", "album", "artwork")
DEFAULT_GROUP = "GBA Music"
SCREEN_SIZE = (240, 160)
COVER_STYLE = "fit-blur"         # Changing it converts the covers again
PLAIN_BACKGROUND = "0x202838"   # Background when the album has no cover (dark blue grey)


# "01 - Title", "01. Title", "1_Title", "01 Title" -> "Title"
TRACK_PREFIX = re.compile(r"^\s*\d+\s*[-._)]*\s*")


def song_title(path):
    """Song title from the file name, without the track number."""
    name = os.path.splitext(os.path.basename(path))[0]
    return TRACK_PREFIX.sub("", name) or name


# ---------------------------------------------------------------------------
# ffmpeg
# ---------------------------------------------------------------------------
def windows_user_folders():
    """Possible C:\\Users\\<name> folders. The devkitPro MSYS2 shell starts with an almost
    empty environment (no USERPROFILE or LOCALAPPDATA), so several sources are tried."""
    folders = []
    if os.environ.get("USERPROFILE"):
        folders.append(os.environ["USERPROFILE"])
    if os.environ.get("LOCALAPPDATA"):
        folders.append(os.path.dirname(os.path.dirname(os.environ["LOCALAPPDATA"])))
    # Python itself is usually installed in C:\Users\<name>\AppData\Local\Programs
    parts = os.path.abspath(sys.executable).split(os.sep)
    if len(parts) > 2 and parts[1].lower() == "users":
        folders.append(os.sep.join(parts[:3]))
    for variable in ("USERNAME", "USER", "LOGNAME"):
        if os.environ.get(variable):
            folders.append(os.path.join(os.environ.get("SystemDrive", "C:") + os.sep, "Users",
                                        os.environ[variable]))
    unique = []
    for folder in folders:
        if folder.lower() not in (f.lower() for f in unique) and os.path.isdir(folder):
            unique.append(folder)
    return unique


def find_ffmpeg(path=None):
    """Finds ffmpeg. The devkitPro MSYS2 shell doesn't see the Windows PATH,
    so the usual Windows install folders are checked too."""
    candidates = [path, os.environ.get("FFMPEG"), "ffmpeg"]
    found = [shutil.which(c) for c in candidates if c]
    if os.name == "nt":
        for home in windows_user_folders():
            local = os.path.join(home, "AppData", "Local")
            found.append(os.path.join(local, "Microsoft", "WinGet", "Links", "ffmpeg.exe"))
            found += sorted(glob.glob(os.path.join(local, "Microsoft", "WinGet", "Packages", "*FFmpeg*",
                                                   "*", "bin", "ffmpeg.exe")), reverse=True)
            found.append(os.path.join(home, "scoop", "shims", "ffmpeg.exe"))
        found += [r"C:\ProgramData\chocolatey\bin\ffmpeg.exe",
                  r"C:\ffmpeg\bin\ffmpeg.exe",
                  r"C:\Program Files\ffmpeg\bin\ffmpeg.exe"]
    for candidate in found:
        if candidate and os.path.isfile(candidate):
            return candidate
    return None


def find_ffprobe(ffmpeg):
    folder, name = os.path.split(ffmpeg)
    ffprobe = os.path.join(folder, name.lower().replace("ffmpeg", "ffprobe"))
    return ffprobe if os.path.isfile(ffprobe) else shutil.which("ffprobe")


def run(command):
    return subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace")


def read_tags(ffprobe, path):
    """Returns the tags of an audio file (lowercase keys) and whether it has an embedded cover."""
    if not ffprobe:
        return {}, False
    result = run([ffprobe, "-v", "error", "-print_format", "json",
                  "-show_entries", "format_tags:stream_tags:stream=codec_type:stream_disposition=attached_pic",
                  path])
    if result.returncode != 0:
        return {}, False
    try:
        info = json.loads(result.stdout or "{}")
    except json.JSONDecodeError:
        return {}, False
    tags = {}
    # Stream tags first (ogg/opus keep them there), format tags win
    for stream in info.get("streams", []):
        if stream.get("codec_type") == "audio":
            tags.update({k.lower(): v for k, v in stream.get("tags", {}).items()})
    tags.update({k.lower(): v for k, v in info.get("format", {}).get("tags", {}).items()})
    has_cover = any(s.get("codec_type") == "video" and s.get("disposition", {}).get("attached_pic")
                    for s in info.get("streams", []))
    return tags, has_cover


def tag_number(value):
    """'3/12' -> 3, '' -> None"""
    try:
        return int(str(value).split("/")[0].strip())
    except ValueError:
        return None


# ---------------------------------------------------------------------------
# Record of the converted files
# ---------------------------------------------------------------------------
def file_stamp(path):
    info = os.stat(path)
    return {"size": info.st_size, "mtime": int(info.st_mtime)}


def load_record():
    try:
        with open(RECORD_PATH, encoding="utf-8") as file:
            record = json.load(file)
        if record.get("version") == RECORD_VERSION:
            return record
    except (FileNotFoundError, json.JSONDecodeError):
        pass
    return {"version": RECORD_VERSION, "sources": {}, "songs": {}, "cover": None}


def save_record(record):
    with open(RECORD_PATH, "w", encoding="utf-8", newline="\n") as file:
        json.dump(record, file, indent=1, ensure_ascii=False, sort_keys=True)


# ---------------------------------------------------------------------------
# Album
# ---------------------------------------------------------------------------
def list_files(extensions):
    if not os.path.isdir(ALBUM_FOLDER):
        return []
    return sorted((os.path.join(ALBUM_FOLDER, name) for name in os.listdir(ALBUM_FOLDER)
                   if os.path.splitext(name)[1].lower() in extensions),
                  key=lambda p: os.path.basename(p).lower())


def has_album():
    return bool(list_files(AUDIO_EXTENSIONS))


def read_sources(ffprobe, record):
    """Returns the info (tags, stamp) of every song in the Album folder, probing only the changed ones."""
    sources = []
    for path in list_files(AUDIO_EXTENSIONS):
        name = os.path.basename(path)
        stamp = file_stamp(path)
        known = record["sources"].get(name)
        if known and known["stamp"] == stamp:
            info = known
        else:
            tags, has_cover = read_tags(ffprobe, path)
            info = {"stamp": stamp, "tags": tags, "has_cover": has_cover}
        sources.append((path, info))
    return sources


def plan_songs(sources, group_arg):
    """Decides the order, group and title of each song. Returns [(source path, raw name)], album title."""
    tags = [info["tags"] for _, info in sources]

    if all(tag_number(t.get("track", "")) for t in tags):
        order = sorted(range(len(sources)), key=lambda i: (tag_number(tags[i].get("disc", "")) or 1,
                                                            tag_number(tags[i]["track"]),
                                                            os.path.basename(sources[i][0]).lower()))
    else:
        order = list(range(len(sources)))   # Already sorted by file name

    if group_arg:
        group = group_arg
    else:
        artists = Counter(t.get("album_artist") or t.get("albumartist") or t.get("artist") for t in tags)
        artists.pop(None, None)
        artists.pop("", None)
        group = artists.most_common(1)[0][0] if artists else DEFAULT_GROUP

    albums = Counter(t.get("album") for t in tags)
    albums.pop(None, None)
    albums.pop("", None)
    album_title = albums.most_common(1)[0][0] if albums else None

    plan = []
    for track, i in enumerate(order, start=1):
        path = sources[i][0]
        title = tags[i].get("title") or song_title(path)
        plan.append((path, song_file_name(group, track, title)))
    return plan, album_title


def convert_song(ffmpeg, source, output):
    result = run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", source,
                  "-vn", "-ac", "1", "-ar", str(SAMPLE_RATE), "-f", "s8", output])
    if result.returncode != 0:
        print(result.stderr.strip())
        print(f"[ERROR]: ffmpeg failed converting {source}")
        if os.path.exists(output):
            os.remove(output)
        sys.exit(1)


def choose_cover(sources):
    """Returns (path, stream) of the cover: an image file in the folder, or the
    embedded cover of a song. stream is None for image files."""
    images = list_files(IMAGE_EXTENSIONS)
    if images:
        for wanted in COVER_NAMES:
            for path in images:
                stem = os.path.splitext(os.path.basename(path))[0].lower()
                if stem == wanted or stem.startswith(wanted):
                    return path, None
        return images[0], None
    for path, info in sources:
        if info["has_cover"]:
            return path, "embedded"
    return None, None


def convert_cover(ffmpeg, source):
    """Saves the cover as the background. source None: a plain dark background."""
    width, height = SCREEN_SIZE
    command = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y"]
    if source is None:
        command += ["-f", "lavfi", "-i", f"color=c={PLAIN_BACKGROUND}:s={width}x{height}"]
    else:
        # The whole cover, as big as it fits (a square cover is 160x160 in the middle),
        # over a blurred and darker copy of itself that fills the rest of the screen:
        # nothing is cut and there are no black bars.
        command += ["-i", source, "-filter_complex",
                    f"[0:v:0]split=2[fill][cover];"
                    f"[fill]scale={width}:{height}:force_original_aspect_ratio=increase,crop={width}:{height},"
                    f"gblur=sigma=10,eq=brightness=-0.15:saturation=0.75[back];"
                    f"[cover]scale={width}:{height}:force_original_aspect_ratio=decrease:flags=lanczos[front];"
                    f"[back][front]overlay=(W-w)/2:(H-h)/2"]
    command += ["-frames:v", "1", "-pix_fmt", "rgb24", "-update", "1", BACKGROUND_PATH]
    result = run(command)
    if result.returncode != 0:
        print(result.stderr.strip())
        print(f"[ERROR]: ffmpeg failed converting the cover {source or ''}")
        sys.exit(1)


def import_album(group=None, ffmpeg_path=None):
    """Converts the Album folder. Returns the album title from the tags (or None).
    Does nothing (returns None) when the Album folder has no songs."""
    if not has_album():
        return None

    ffmpeg = find_ffmpeg(ffmpeg_path)
    if not ffmpeg:
        print("[ERROR]: ffmpeg not found. Install it (winget install ffmpeg) or use")
        print("         make FFMPEG=<path to ffmpeg> / --ffmpeg <path to ffmpeg>")
        sys.exit(1)
    ffprobe = find_ffprobe(ffmpeg)
    if not ffprobe:
        print("[WARNING]: ffprobe not found, the song tags won't be read")

    os.makedirs(SONG_FOLDER, exist_ok=True)
    record = load_record()
    sources = read_sources(ffprobe, record)
    if len(sources) > 99:
        print(f"[ERROR]: {len(sources)} songs in {ALBUM_FOLDER}, the maximum is 99")
        sys.exit(1)
    plan, album_title = plan_songs(sources, group)

    # Songs already converted from the same (unchanged) source file: raw name by source
    converted_before = {}
    for raw_name, known in record["songs"].items():
        path = os.path.join(SONG_FOLDER, raw_name)
        source = os.path.join(ALBUM_FOLDER, known["source"])
        if os.path.exists(path) and os.path.exists(source) and known["stamp"] == file_stamp(source):
            converted_before[known["source"]] = raw_name

    # A song that only changed its name (new track number or title) is renamed,
    # not converted again. Moved to a temporary name first, so two songs can swap names.
    moving = {}
    for source, name in plan:
        old_name = converted_before.get(os.path.basename(source))
        if old_name and old_name != name + ".raw":
            temporary = os.path.join(SONG_FOLDER, old_name + ".moving")
            os.replace(os.path.join(SONG_FOLDER, old_name), temporary)
            moving[source] = (old_name, temporary)

    songs = {}
    converted = 0
    for source, name in plan:
        raw_name = name + ".raw"
        output = os.path.join(SONG_FOLDER, raw_name)
        if source in moving:
            old_name, temporary = moving[source]
            print(f"Renamed {old_name} -> {raw_name}")
            os.replace(temporary, output)
        elif converted_before.get(os.path.basename(source)) != raw_name:
            print(f"{os.path.basename(source)} -> {output}")
            convert_song(ffmpeg, source, output)
            converted += 1
        songs[raw_name] = {"source": os.path.basename(source), "stamp": file_stamp(source)}
    record["songs"] = songs
    wanted = {raw_name.lower() for raw_name in songs}

    # The AAS_Data folder only keeps the songs of the Album folder
    for path in glob.glob(os.path.join(SONG_FOLDER, "*.raw")):
        raw_name = os.path.basename(path)
        if raw_name.lower() not in wanted:
            print(f"Removed {path} (not in {ALBUM_FOLDER})")
            os.remove(path)
    record["sources"] = {os.path.basename(path): info for path, info in sources}

    # Cover (graphics/background.png is generated, not in git: always written from here)
    cover, embedded = choose_cover(sources)
    if cover:
        cover_info = {"source": os.path.basename(cover), "embedded": bool(embedded), "stamp": file_stamp(cover),
                      "style": COVER_STYLE}
    else:
        cover_info = {"source": None}
    if record["cover"] != cover_info or not os.path.exists(BACKGROUND_PATH):
        if not cover:
            print(f"[WARNING]: no cover found in {ALBUM_FOLDER}, using a plain background")
        else:
            what = f"cover of {os.path.basename(cover)}" if embedded else os.path.basename(cover)
            print(f"{what} -> {BACKGROUND_PATH}")
        convert_cover(ffmpeg, cover)
    record["cover"] = cover_info

    save_record(record)
    print(f"{ALBUM_FOLDER} folder: {len(plan)} song(s), {converted} converted")
    return album_title


def main():
    parser = argparse.ArgumentParser(description="Convert the songs and cover of the Album folder")
    parser.add_argument("-g", "--group", help="Group name (default: the artist tags)")
    parser.add_argument("--ffmpeg", help="Path to the ffmpeg executable")
    args = parser.parse_args()

    if not has_album():
        print(f"[ERROR]: no songs found in the {ALBUM_FOLDER} folder!")
        sys.exit(1)
    title = import_album(args.group, args.ffmpeg)
    if title:
        print(f"Album title from the tags: {title}")


if __name__ == "__main__":
    main()
