#!/usr/bin/env python3
"""Refuse anything that does not belong in this repository.

The rule is an allowlist: only small text files of known kinds may be
committed. Disc images, archives, game executables, extracted assets, large
binaries and build output are all refused, whatever they are named.

  tools/check_repo.py            check every tracked or addable file
  tools/check_repo.py --history  also check every file in every past commit

Exit status is 0 when clean, 1 when something was refused, 2 when the check
itself could not run.
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path, PurePosixPath

MAX_BYTES = 512 * 1024
MAX_TABLE_VALUES = 1024
MAX_ENCODED_RUN = 512

ALLOWED_SUFFIXES = {
    ".c", ".h", ".cpp", ".hpp", ".inc", ".s", ".pica",
    ".py", ".sh", ".ps1", ".bat", ".cmake", ".mk",
    ".md", ".txt", ".json", ".csv", ".tsv", ".yml", ".yaml", ".toml",
}
ALLOWED_NAMES = {
    "Makefile", "CMakeLists.txt", ".gitignore", ".gitattributes",
    ".editorconfig", ".clang-format", "LICENSE",
}
REFUSED_DIRS = {
    "build", "cmakefiles", "game", "orig", "extracted", "dump", "__pycache__",
}
# Our own folders that have to carry a refused name. The game's sources ask for
# "game/gc_fused.h", and our replacement is found by that name.
OWN_DIRS = {"platform/n3ds/compat/game"}

# (offset, bytes, what it is). Every binary is refused anyway; this list only
# makes the message say what was caught.
SIGNATURES = [
    (0x1C, bytes.fromhex("C2339F3D"), "GameCube disc image"),
    (0x18, bytes.fromhex("5D1C9EA3"), "Wii disc image"),
    (0, b"CISO", "compressed disc image"),
    (0, b"WBFS", "Wii disc image"),
    (0, b"RVZ\x01", "compressed disc image"),
    (0, b"WIA\x01", "compressed disc image"),
    (0, bytes.fromhex("01C00BB1"), "compressed disc image"),
    (0, b"FSYS", "game asset archive"),
    (0, b"Yaz0", "compressed game asset"),
    (0, b"Yay0", "compressed game asset"),
    (0, b"RARC", "game asset archive"),
    (0, b"7z\xBC\xAF\x27\x1C", "7z archive"),
    (0, b"PK\x03\x04", "zip archive"),
    (0, b"Rar!", "rar archive"),
    (0, b"\x1F\x8B", "gzip archive"),
    (0, b"\xFD7zXZ", "xz archive"),
    (0, b"BZh", "bzip2 archive"),
    (0, b"\x28\xB5\x2F\xFD", "zstd archive"),
    (0x101, b"ustar", "tar archive"),
    (0, b"\x7FELF", "compiled program"),
    (0, b"MZ", "Windows program"),
    (0, b"3DSX", "3DS program"),
    (0, b"SMDH", "3DS program data"),
    (0, b"DVLB", "compiled 3DS shader"),
    (0x100, b"NCSD", "3DS cartridge image"),
    (0x100, b"NCCH", "3DS program"),
    (0, b"!<arch>\n", "compiled library"),
    (0, b"\x89PNG", "picture"),
    (0, b"\xFF\xD8\xFF", "picture"),
    (0, b"GIF8", "picture"),
    (0, b"RIFF", "sound or video"),
    (0, b"OggS", "sound"),
    (0, b"ID3", "sound"),
]

EMAIL = re.compile(r"[\w.+-]+@[\w-]+(?:\.[\w-]+)*\.[A-Za-z]{2,}")
EMAIL_OK = re.compile(r"@(users\.noreply\.github\.com|example\.(com|org))$", re.I)
HOME_PATH = re.compile(
    r"(?:[A-Za-z]:[\\/]+Users[\\/]+|/home/|/Users/)[A-Za-z0-9_.-]+")
ENCODED_RUN = re.compile(r"[A-Za-z0-9+/=]{%d,}" % (MAX_ENCODED_RUN + 1))
ESCAPED_RUN = re.compile(
    r"(?:\\x[0-9A-Fa-f]{1,2}|\\[0-7]{1,3}){%d,}" % (MAX_ENCODED_RUN + 1))
COMMENTS = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
NUMBER = r"[-+]?(?:0[xX][0-9A-Fa-f]+|\d+(?:\.\d*)?(?:[eE][-+]?\d+)?)[uUlLfF]*"
NUMBER_RUN = re.compile(r"(?:%s[\s,{}()]+){%d,}" % (NUMBER, MAX_TABLE_VALUES + 1))


def identify(data):
    for offset, magic, name in SIGNATURES:
        if data[offset:offset + len(magic)] == magic:
            return name
    return "binary file"


def check_blob(path, data):
    """Return the reasons why this file may not be committed."""
    problems = []
    p = PurePosixPath(path)

    for part in () if str(p.parent) in OWN_DIRS else p.parts[:-1]:
        if part.lower() in REFUSED_DIRS or part.lower().startswith("build-"):
            problems.append(f"is inside '{part}/', which holds build output or game files")
            break
    if p.name not in ALLOWED_NAMES and p.suffix.lower() not in ALLOWED_SUFFIXES:
        problems.append(f"'{p.suffix or p.name}' is not an allowed kind of file")
    if len(data) > MAX_BYTES:
        problems.append(f"is {len(data)} bytes; the limit is {MAX_BYTES}")

    text = None
    if b"\x00" not in data:
        try:
            text = data.decode("utf-8")
        except UnicodeDecodeError:
            pass
    if text is None:
        problems.append(f"is not text: {identify(data)}")
        return problems

    if ENCODED_RUN.search(text) or ESCAPED_RUN.search(text):
        problems.append("holds a long encoded block, which could be embedded data")
    if NUMBER_RUN.search(COMMENTS.sub(" ", text)):
        problems.append(f"holds a table of more than {MAX_TABLE_VALUES} numbers; "
                        "generate it in code instead")
    for match in EMAIL.finditer(text):
        if not EMAIL_OK.search(match.group()):
            problems.append("holds an email address")
            break
    if HOME_PATH.search(text):
        problems.append("holds a path from someone's own computer")
    return problems


def git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], check=True,
                          stdout=subprocess.PIPE).stdout


def check_worktree(root):
    """Check tracked files plus untracked ones that git would let in."""
    found = []
    staged = {}
    for entry in git(root, "ls-files", "-s", "-z").split(b"\0"):
        if entry:
            meta, name = entry.split(b"\t", 1)
            mode, sha, _stage = meta.split()
            staged[name.decode("utf-8", "surrogateescape")] = (mode, sha)
    others = git(root, "ls-files", "-o", "--exclude-standard", "-z").split(b"\0")
    names = set(staged) | {n.decode("utf-8", "surrogateescape") for n in others if n}

    for name in sorted(names):
        mode, sha = staged.get(name, (None, None))
        if mode == b"160000":
            found.append((name, "is a submodule; only our own code goes in"))
            continue
        path = Path(root, name)
        if mode == b"120000" or path.is_symlink():
            found.append((name, "is a link, not a file"))
            continue
        versions = set()
        if sha is not None:
            versions.add(git(root, "cat-file", "blob", sha.decode()))
        if path.is_file():
            versions.add(path.read_bytes())
        reasons = {r for data in versions for r in check_blob(name, data)}
        found.extend((name, r) for r in sorted(reasons))
    return found, len(names)


def check_history(root):
    if git(root, "rev-parse", "--is-shallow-repository").strip() == b"true":
        raise RuntimeError("this is a shallow clone, so past commits can't be checked")
    found = []
    seen = set()
    for commit in git(root, "rev-list", "--all").decode().split():
        for entry in git(root, "ls-tree", "-r", "-z", commit).split(b"\0"):
            if not entry or entry in seen:
                continue
            seen.add(entry)
            meta, raw = entry.split(b"\t", 1)
            mode, kind, sha = meta.split()
            name = raw.decode("utf-8", "surrogateescape")
            where = f"{name} (commit {commit[:9]})"
            if kind != b"blob" or mode == b"120000":
                found.append((where, "is a submodule or a link"))
                continue
            data = git(root, "cat-file", "blob", sha.decode())
            found.extend((where, r) for r in check_blob(name, data))
    return found, len(seen)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--history", action="store_true",
                        help="also check every file in every past commit")
    parser.add_argument("--root", default=Path(__file__).resolve().parent.parent)
    args = parser.parse_args()
    try:
        found, count = check_worktree(args.root)
        past = 0
        if args.history:
            more, past = check_history(args.root)
            found += more
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"check_repo: could not run: {error}", file=sys.stderr)
        return 2
    for name, reason in found:
        print(f"REFUSED {name!r}: {reason}")
    if found:
        return 1
    extra = f" and {past} past file versions" if args.history else ""
    print(f"check_repo: {count} files{extra} are clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
