#!/usr/bin/env python3
"""Make a local checkout of the decomp play movies through platform/n3ds/movie.

    tools/fix_movies.py DECOMP            change the two files in place
    tools/fix_movies.py DECOMP --check    only say whether every spot is found

The game's movie player hands its decoder bare addresses and believes every size
in the file, so a damaged movie could write past its buffers. These changes pass
the sizes along and check each frame when it has been read. When something is
wrong they set the player's own error state, and the game ends the movie as it
does after a failed decode. Nothing changes for a movie that is in order.

Running it twice does no harm; a spot that is no longer there is an error.
"""
import os
import sys

GS = "src/game/pxdvs/GSAPI/GSmovie/"
PLAYER, STREAM = GS + "GSmovie.cpp", GS + "movieStream.cpp"
FIRST = "#pragma pool_strings off\n"

# (file, text there now, new text). Each has to be there exactly once.
SPOTS = [
    (PLAYER, FIRST, FIRST + '#include "xd_movie.h"\n'),
    (STREAM, FIRST, FIRST + '#include "xd_movie.h"\n'),
    # The game refuses other versions here already. An impossible header goes the same way.
    (PLAYER, "if (p->header.version != 0x11000) {", "if (p->header.version != 0x11000 || !xd_movie_header_ok(p)) {"),
    (STREAM, "THPVideoDecode(data, ts->ytexture, ts->utexture, ts->vtexture, p->thpWork);",
     "xd_movie_picture(p, data, GC_AT(s32, sizes, 0), ts->ytexture, ts->utexture, ts->vtexture);\n"
     "                /* xd n3ds: the next good picture would clear videoError again */\n"
     "                if (err != 0) p->dvdError = err;"),
    (STREAM, "ab->validSample = THPAudioDecode(ab->buffer, data + GC_AT(s32, sizes, 0) * p->curAudioTrack, 0);",
     "int xdError;\n"
     "            ab->validSample = xd_movie_sound(p, ab->buffer, data + GC_AT(s32, sizes, 0) * p->curAudioTrack,\n"
     "                                             GC_AT(s32, sizes, 0), &xdError);\n"
     "            if (xdError != 0) {\n"
     "                p->dvdError = xdError;\n"
     "                p->state = 5;\n"
     "            }"),
    (STREAM, "        p->nextSize = GC_AT(u32, p->readBuffer[p->readWriteIdx].ptr, 0);\n",
     "        if (!xd_movie_frame_ok(p, p->readBuffer[p->readWriteIdx].ptr, size,\n"
     "                               !(p->playFlag & 1) && (u32)(p->readFrame + p->initReadFrame) + 1 >= p->header.numFrames)) {\n"
     "            /* xd n3ds: read no more, decode nothing of it, and let the game end the movie */\n"
     "            p->readBuffer[p->readWriteIdx].isValid = 0;\n"
     "            p->nextSize = 0;\n"
     "            p->dvdError = 1;\n"
     "            p->state = 5;\n"
     "            return;\n"
     "        }\n"
     "        p->nextSize = GC_AT(u32, p->readBuffer[p->readWriteIdx].ptr, 0);\n"),
]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    root, check = sys.argv[1], "--check" in sys.argv
    files, lost = {}, []
    for name, old, new in SPOTS:
        text = files.get(name)
        if text is None:
            with open(os.path.join(root, name), encoding="utf-8", newline="") as f:
                text = files[name] = f.read()
        if text.count(new) == 1:
            continue
        if text.count(old) != 1:
            lost.append(f"found {text.count(old)} times: {name}: {old.strip()}")
            continue
        files[name] = text.replace(old, new)
    if lost:
        print("\n".join(lost))
        return 1
    if not check:
        for name, text in files.items():
            with open(os.path.join(root, name), "w", encoding="utf-8", newline="") as f:
                f.write(text)
    print(f"{len(SPOTS)} spots in {len(files)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
