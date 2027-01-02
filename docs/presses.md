# Presses from a file

For a test run on an emulator with nobody at the buttons. A file `/3ds/pokemon-xd/presses.txt` on the SD card, beside the disc,
says what is pressed and when. It is in the same program as everything else. Without the file nothing of it runs, and with
it the log says so:

```
presses: 0.412 s, /3ds/pokemon-xd/presses.txt is there: its 25 steps press buttons by themselves
```

`tools/presses/new-game.txt` is a ready one: from the start of the game to its first room, and a few steps there. Copy it
to the SD card under the name above. It is for a memory card without a saved game.

The presses go in where the real buttons do (`platform/n3ds/pad/pad.c`), so the game can't tell them apart. The
real buttons work beside them. The log has a line for each step when it begins, and each press and release.

## The lines

One step to a line, done one after another. What stands behind `#` is a note.

| Line | What it does |
|---|---|
| `wait menu 65 opens` | waits until the log has a line of the kind `menu:` with the text `65 opens` in it, behind the one that the last such step found |
| `hold A 0.3` | holds the button for so many seconds, then nothing for 0.15 |
| `pause 2` | nothing for 2 seconds |
| `tap A until hero can walk` | like `wait`, and presses the button for 0.15 s, every 0.6 s at most, and only when the log has had nothing new for 0.45 s, so that it doesn't hit what just opens |
| `patience 300` | how long each later `wait` and `tap` tries, 180 seconds if nothing is said. After that no more buttons are pressed, and the log says so |

Buttons: `A B X Y Start Select L R ZL ZR Up Down Left Right`, and the circle pad all the way: `Pad-Up Pad-Down Pad-Left
Pad-Right`. `+` joins some: `hold B+Pad-Up 1`.

A mistake in the file stops the program at once with the number of the line. Lines of the kinds `button:`, `start:`, `disc:`
and `time:` can't be waited for; what the others look like is in [game-program.md](game-program.md).
