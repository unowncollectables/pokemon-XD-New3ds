# Sound: how the port should do it

**State:** the mixer, the decoder, the music player and the 3DS output are here and tested on a
PC. Nothing has been heard on a 3DS or in an emulator. Two parts that this page describes are
**not here yet**, so the game's own sound can't play:

- the layer that puts the game's sound library on top of the mixer. It needs the port's system
  layer, which isn't here either.
- the reverb, which still has to be written. The mixer only offers the place for it
  (`XdEffect` in `xd_sound.h`).

## Decision

Keep the game's own sound library (MusyX 2.0.3) as it is, and replace the four files at the
bottom of it that give orders to the GameCube's sound chip. Mix the voices ourselves on the
New 3DS's extra core. The 3DS sound chip plays the finished stereo mix.

Do not port the PC port's re-creation of the GameCube sound chip.

## The two ways, from the source

| | Re-create the GameCube chip | Replace the voice layer (chosen) |
|---|---|---|
| What runs | the chip's own program, read from the player's disc, one instruction at a time, with fast versions of its busiest loops | our mixer, told directly what each voice does |
| Cost, 32 voices, ESTIMATE | 1.5 to 2.3 GHz without the fast loops, 260 to 390 MHz with all of them | about 135 MHz, of 804 |
| Needs | the chip's program, the chip's tables, cycle-like bookkeeping | nothing from the disc but the sounds |
| Closest to the console | sample for sample | same notes, volumes, pitch and timing; a different interpolation filter |

The estimates come from published ARM11 timings and compiler output. One outside measurement
exists: PuebloCTR's author reports 0.38 ms for a 5 ms block of software mixing on a real New
3DS, and 0.55 ms with reverb, which is 8 to 11 % of a core. Ours should land near that.

## What the game asks for

- 64 voices at most, 48 for music and 16 for effects, in one studio, stereo.
- 32,000 Hz, a step every 160 samples (200 a second), with pitch and envelope changing every
  32 samples inside it.
- One reverb, on every voice that has a send. Streamed music has none.
- Two stereo music streams, 32 KB a side in a ring, refilled from the disc in halves.
- Callbacks: a stream wants data, a voice ended, a voice was dropped for lack of chip time.
- On the console all of this ran as an interrupt.

## How it fits together

1. The mixer's thread notices room in the queue and posts an interrupt (`xd_irq_post`).
2. At its next safe point the game's thread runs the library. Each run writes one 5 ms tick:
   what every voice does. Up to 8 ticks (40 ms) may wait.
3. The mixer turns ticks into sound, runs the reverb on the sends and hands blocks to the chip.

So a frame may take up to about 40 ms before the sound breaks, and a new sound starts up to
60 ms after the game asks for it (40 waiting, 20 in the chip's buffers). `XD_TICKS_AHEAD`
trades one for the other.

Three things need care:

- **Stream buffers:** the library overwrites what it thinks has been heard. The mixer may be
  40 ms behind, so positions have to be reported late, and a stopped stream has to be silenced
  in the ticks already waiting (`xd_sound_cancel`).
- **Reverb settings:** the game frees and remakes the reverb's memory while it may be running
  on another core. `xd_out_lock` is there to guard it.
- **Pace:** the chip runs at about 32,728 Hz. Ticks follow the finished 32,000 Hz blocks, not
  the chip's frames, or the music would play 2.3 % fast.

## Cost on the ARM11

ESTIMATES, without cache misses. Not timed on a 3DS.

- decode 16 cycles a sample, interpolate 29, envelope 14, each output or send 13
- about 111 cycles a sample for a voice with stereo output and stereo send: 0.44 % of an
  804 MHz core
- a reverb in single precision about 270 cycles a sample a side: 2 to 3 % of a core. The
  decomp's exact C version comes out at roughly 1,000 to 1,400.
- 24 voices with such a reverb: about 14 % of one core. All 64: about 32 %.

The library's own logic runs on the game's thread and has not been estimated.

## What differs from the console

- Interpolation is a 4-point cubic. The chip used a table from its ROM.
- Volume ramps run in a straight line to the target. The console's steps were whole numbers
  and it corrected the remainder in the next tick.
- The low-pass filter is applied after interpolation, before the envelope. Where the chip does
  it was not checked.
- The console dropped voices when its chip ran out of time, which by the library's own table is
  at roughly 53 voices with reverb. Here nothing is dropped unless a limit is set.
- The time-difference panning changes one sample every four. The console's rate is not known.

## Not supported

There is no plan for a second studio, studio inputs, Dolby Pro Logic II, headphone surround,
the compressor, or virtual samples. The layer under the library has to stop with a message if the
game ever asks for one. In the decomp the
game starts one studio with flags that ask for none of these, and no game file names the
functions for studio inputs or virtual samples. Its mono and stereo setting is handled inside
the library and needs nothing here.

## Corrections to the earlier research

- **Version:** the library is 2.0.3, by the decomp's own build file.
- **Hardware voices cannot feed the reverb.** The chip has effect sends, but libctru never
  calls the program back with them. Everything with reverb has to be mixed by the processor.
- **There is a spare core.** The New 3DS's third core can take the mixer if the program's
  header allows it. The code falls back to the default core and reports where it went.

## Files, in `platform/n3ds/audio`

| File | What it is |
|---|---|
| `xd_adpcm` | decoder, stream headers, looping in the middle of a frame |
| `xd_wave` | cuts a looped sound into pieces a chip can queue |
| `xd_music` | plays a streamed music file on its own, without the library |
| `xd_voice` | the mixer: 64 voices, pitch, envelopes, sends, filter |
| `xd_sound` | the queue between the library's side and the mixer |
| `xd_out.h`, `xd_out_ndsp` | output through the 3DS sound chip |

The mixer asks for core 2. That needs the program's header to allow it, and
`osSetSpeedupEnable(true)`.

## Tests

`tools/test.sh` runs these. All sound in them is made up.

| Test | Checked |
|---|---|
| Decoder | 2.57 million samples equal a reference written from the format's definition |
| Decoder against ffmpeg's (needs ffmpeg) | 64,000 samples equal once the chip's rounding, which ffmpeg leaves out, is left out here too |
| Loops | 40 million samples over 20,000 loop points equal |
| Streamed music | equal over 3 loops, no gaps with reads up to 400 ms late. Reads 5 seconds late do leave gaps, as they must |
| Mixer | a 1 kHz tone keeps its level, with everything else 66 to 85 dB below it |
| 3DS output against a stand-in chip | 657,000 mixed samples in order, 200 ticks a second, both sides of a stream starting in the same chip frame |

## Outside sources read

Nothing was copied. Facts, names, structure layouts and numbers only.

| For | Read |
|---|---|
| `xd_adpcm`, `xd_wave` | the ADPCM format as general knowledge; the game's `GSsnd/sndStream.cpp` and `GSsnd.cpp` for its stream header; the PC port's `dsp_core.cpp` for the rounding |
| `xd_music` | the same, and libctru's `ndsp` for what the chip can queue |
| `xd_voice`, `xd_sound` | MusyX `hw_dspctrl.c` and `hardware.c` in the decomp; the PC port's `platform/audio/dsp`, for what the chip's program does |
| `xd_out_ndsp`, `tests/audio/fake3ds` | libctru's `ndsp` headers and source, `synchronization.h`, `thread.h`; comments in PuebloCTR's `audio_3ds.cpp` for its measured times |

## Not verified

- Nothing has been heard on a 3DS or in an emulator, and nothing was built with devkitARM. The
  3DS output was checked against libctru's headers and run against a stand-in for the chip.
- No sound from the game was used. The stream header layout follows the game's code and has
  not been compared with a real file.
- Real voice counts in battle, and so the real cost.
