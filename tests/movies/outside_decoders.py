#!/usr/bin/env python3
"""Checks our movie decoder against decoders that nobody here wrote.

  test_movies dump FOLDER             writes films and our decode of them
  outside_decoders.py FOLDER FFMPEG   lets ffmpeg play the same .thp files, and open the last
                                      picture of each again as an ordinary JPEG

ffmpeg finds the pictures and the sound in the file by itself, so this checks the file layout
too. Its picture transform rounds in its own way: one level of difference is allowed, in few
pixels. (In more of them in the coarse film, whose flat blocks often lie exactly half way
between two levels.) Its sound decoder leaves out the rounding that the console does. So the sound is done
here once more without it, to compare with ffmpeg, and once with it, to compare with ours.
Films with one channel are left to test_movies: ffmpeg expects a shorter sound header in them
than the game's decoder does.
If Python's Pillow is there, its JPEG decoder is asked as well.
"""
import struct
import subprocess
import sys

import numpy as np

folder, ffmpeg = sys.argv[1:3]
failed = False


def run(name, *options):
    r = subprocess.run([ffmpeg, "-v", "error", "-i", f"{folder}/{name}", *options, "-"], capture_output=True)
    return r.stdout


def report(what, a, b, most_share):
    global failed
    if a.shape != b.shape or not a.size:
        print(f"FAILED {what}: {a.size} values against {b.size}")
        failed = True
        return
    d = np.abs(a.astype(int) - b.astype(int))
    share = float((d > 0).mean())
    ok = d.max() <= 1 and share <= most_share
    failed |= not ok
    print(f"{'ok    ' if ok else 'FAILED'} {what}: {a.size} values, {100 * share:.2f} % differ, by at most {d.max()}")


def sound_blocks(b):
    """(coefficients, past, frames, samples) for each channel of each frame's block"""
    count, size = struct.unpack(">I", b[0x14:0x18])[0], struct.unpack(">I", b[0x18:0x1C])[0]
    at = struct.unpack(">I", b[0x28:0x2C])[0]
    for _ in range(count):
        following, _, picture, _ = struct.unpack(">4I", b[at:at + 16])
        s = at + 16 + picture
        second, n = struct.unpack(">II", b[s:s + 8])
        coefs = struct.unpack(">32h", b[s + 8:s + 72])
        past = struct.unpack(">4h", b[s + 72:s + 80])
        for ch in range(2 if second else 1):
            yield ch, coefs[16 * ch:16 * ch + 16], past[2 * ch:2 * ch + 2], b[s + 80 + ch * second:], n
        at += size
        size = following


def decode(b, rounding):
    out = ([], [])
    state = {}
    for ch, c, past, data, n in sound_blocks(b):
        # ffmpeg takes the past from the first block and carries its own on from there; so must this
        h1, h2 = past if rounding or ch not in state else state[ch]
        for i in range(n):
            f = i // 14 * 8
            head, byte = data[f], data[f + 1 + i % 14 // 2]
            nib = byte & 15 if i % 2 else byte >> 4
            nib -= 16 * (nib > 7)
            p = head >> 4 & 7
            v = (nib << (head & 15) + 11) + rounding + c[2 * p] * h1 + c[2 * p + 1] * h2 >> 11
            h1, h2 = max(-32768, min(32767, v)), h1
            out[ch].append(h1)
        state[ch] = h1, h2
    return np.array([x for x in out if x], dtype=int).T


for name in ("plain", "fine", "coarse", "pauses"):
    film = open(f"{folder}/{name}.thp", "rb").read()
    width, height = struct.unpack(">II", film[0x44:0x4C])
    ours = np.fromfile(f"{folder}/{name}.yuv", np.uint8)
    planar = ("-f", "rawvideo", "-pix_fmt", "yuvj420p", "-fps_mode", "passthrough", "-map", "0:v:0")
    share = 0.15 if name == "coarse" else 0.03
    report(name + " pictures, ffmpeg's THP", ours, np.frombuffer(run(name + ".thp", *planar), np.uint8), share)
    last = ours[-(width * height * 3 // 2):]
    report(name + " last picture, ffmpeg's JPEG", last, np.frombuffer(run(name + ".jpg", *planar), np.uint8), share)
    try:
        from PIL import Image
    except ImportError:
        print("NOT RUN: Pillow's JPEG decoder, which is not installed")
    else:
        with Image.open(f"{folder}/{name}.jpg") as j:
            j.draft("YCbCr", None)
            light = np.asarray(j.convert("YCbCr"))[:, :, 0]
        report(name + " last picture's brightness, Pillow's JPEG", last[:width * height], light.reshape(-1), 0.03)
    if name == "pauses":
        continue
    channels = struct.unpack(">I", film[0x50:0x54])[0]
    pairs = np.fromfile(f"{folder}/{name}.s16", np.int16).reshape(-1, 2)[:, ::-1][:, :channels]
    theirs = np.frombuffer(run(name + ".thp", "-map", "0:a:0", "-f", "s16le"), np.int16).reshape(-1, channels)
    report(name + " sound, this script's against ours", decode(film, 1024), pairs, 0)
    report(name + " sound, this script's without rounding against ffmpeg's", decode(film, 0), theirs, 0)
sys.exit(1 if failed else 0)
