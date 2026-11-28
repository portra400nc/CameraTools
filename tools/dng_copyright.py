#!/usr/bin/env python3
"""Embeds a copyright notice, and optionally an artist name, in DNG files.

    python3 tools/dng_copyright.py --copyright "(c) 2026 Your Name" [--artist "Your Name"] <file or folder>...

Writes the TIFF/EXIF tags Copyright (33432) and Artist (315) into each file's
IFD0, where Lightroom, Photoshop and exiftool read them. A folder is searched
for .dng files recursively. The file is changed in place, and its modification
time is kept, so photo libraries sort it as before.

Nothing in the file moves: the script appends a copy of IFD0 with the new tags
to the end of the file and then points the header at it. Every other offset in
the file stays valid, and the image data is not touched. A file that already
carries the same tags is left alone, and a rerun with new text replaces them.

Use --dry-run to list what would change without writing.
"""

import argparse
import os
import struct
import sys
from pathlib import Path

ARTIST = 315
COPYRIGHT = 33432
ASCII = 2
TYPE_SIZES = {1: 1, 2: 1, 3: 2, 4: 4, 5: 8, 6: 1, 7: 1, 8: 2, 9: 4, 10: 8, 11: 4, 12: 8, 13: 4, 16: 8, 17: 8, 18: 8}


class NotTiff(Exception):
    pass


def read_ifd0(f):
    """Returns (byte order, IFD0 offset, entries, next-IFD offset). Each entry is
    (tag, type, count, 4 value bytes as stored), so out-of-line values keep their
    absolute offsets."""
    f.seek(0)
    head = f.read(8)
    if len(head) < 8 or head[:2] not in (b"II", b"MM"):
        raise NotTiff("not a TIFF/DNG file")
    order = "<" if head[:2] == b"II" else ">"
    magic, at = struct.unpack(order + "HI", head[2:])
    if magic != 42:
        raise NotTiff("not a classic TIFF/DNG file")
    f.seek(at)
    (count,) = struct.unpack(order + "H", f.read(2))
    raw = f.read(12 * count + 4)
    if len(raw) < 12 * count + 4:
        raise NotTiff("IFD0 runs past the end of the file")
    entries = [struct.unpack(order + "HHI4s", raw[12 * i:12 * i + 12]) for i in range(count)]
    (next_ifd,) = struct.unpack(order + "I", raw[-4:])
    return order, at, entries, next_ifd


def ascii_value(f, order, entry):
    tag, typ, count, value = entry
    if typ != ASCII:
        return None
    if count <= 4:
        data = value[:count]
    else:
        f.seek(struct.unpack(order + "I", value)[0])
        data = f.read(count)
    return data.rstrip(b"\0").decode("utf-8", "replace")


def stamp(path, wanted, dry_run):
    """Returns a short description of what happened to path."""
    with open(path, "r+b") as f:
        order, ifd_at, entries, next_ifd = read_ifd0(f)
        current = {e[0]: e for e in entries}
        if all(tag in current and ascii_value(f, order, current[tag]) == text for tag, text in wanted.items()):
            return "already set"
        if dry_run:
            return "would set"

        f.seek(0, os.SEEK_END)
        end = f.tell()
        if end % 2:
            f.write(b"\0")
            end += 1
        # Values first, each at an even offset, then the new IFD0 after them.
        kept = [e for e in entries if e[0] not in wanted]
        added = []
        tail = bytearray()
        for tag, text in wanted.items():
            data = text.encode("utf-8") + b"\0"
            if len(data) <= 4:
                added.append((tag, ASCII, len(data), data.ljust(4, b"\0")))
            else:
                added.append((tag, ASCII, len(data), struct.pack(order + "I", end + len(tail))))
                tail += data
                if len(tail) % 2:
                    tail += b"\0"
        new_entries = sorted(kept + added, key=lambda e: e[0])
        new_ifd_at = end + len(tail)
        tail += struct.pack(order + "H", len(new_entries))
        for e in new_entries:
            tail += struct.pack(order + "HHI4s", *e)
        tail += struct.pack(order + "I", next_ifd)

        f.write(tail)
        f.flush()
        os.fsync(f.fileno())
        # Only now point the header at the new IFD0: until this write the file reads as before.
        f.seek(4)
        f.write(struct.pack(order + "I", new_ifd_at))
        f.flush()
        os.fsync(f.fileno())
    return "set"


def dng_files(paths):
    for p in paths:
        p = Path(p)
        if p.is_dir():
            yield from sorted(q for q in p.rglob("*") if q.is_file() and q.suffix.lower() == ".dng" and not q.name.startswith("._"))
        else:
            yield p


def main():
    parser = argparse.ArgumentParser(description="Embed copyright info in DNG files' EXIF.")
    parser.add_argument("paths", nargs="+", help="DNG files or folders to search for them")
    parser.add_argument("--copyright", required=True, help='the notice, for example "(c) 2026 Your Name"')
    parser.add_argument("--artist", help="the photographer's name")
    parser.add_argument("--dry-run", action="store_true", help="list what would change without writing")
    args = parser.parse_args()

    wanted = {COPYRIGHT: args.copyright}
    if args.artist:
        wanted[ARTIST] = args.artist
    wanted = dict(sorted(wanted.items()))

    failed = 0
    counts = {}
    for path in dng_files(args.paths):
        try:
            st = path.stat()
            result = stamp(path, wanted, args.dry_run)
            if result == "set":
                os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))
        except (OSError, NotTiff, struct.error) as e:
            result = "failed"
            failed += 1
            print(f"{path}: failed: {e}", file=sys.stderr)
        else:
            print(f"{path}: {result}")
        counts[result] = counts.get(result, 0) + 1
    if not counts:
        print("no DNG files found", file=sys.stderr)
        return 1
    print(", ".join(f"{n} {r}" for r, n in counts.items()))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
