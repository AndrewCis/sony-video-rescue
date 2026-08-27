# lossmap

**Does this video actually play, and what exactly was lost?**

`lossmap` doesn't repair anything. It looks at a video file and answers two questions that
the rest of the field answers badly or not at all:

1. **Does it play?** Not "does it open" — does it *play*. The file is really decoded and the
   broken frames are counted, with the second each one falls on. Most tools hand you a
   preview thumbnail and let your eye decide. An eye does not count 9,084 broken frames out
   of 10,014.

2. **What was lost, in seconds?** Give it the rescue map from your disk cloner — the sectors
   the drive could not return — and it crosses those byte ranges with the video's own index,
   then answers in the language of whoever has to cut the footage: *"freezes for 1.4 s at
   3:12"*, not *"830 KB missing at offset 110854144"*.

That second one is, as far as a survey of 216 commercial and open-source tools could
establish, something nothing else does. Cloner tools cross bad sectors with *files*
(Atola, DMDE, `ddrutility` all do). None of them cross them with *seconds of video*.

---

## Why it exists

It was extracted from a forensic video-rescue tool built around one real case: a dying
600 GB drive with a photographer's archive on it. The tool clones the drive, carves the
videos out of the raw image, repairs them, recovers their original camera filenames from
orphaned exFAT directory entries, and verifies the result.

`lossmap` is the last of those steps, split off deliberately. Judging a file shouldn't
require linking an entire repair engine — this binary pulls in ffmpeg and four modules, and
not one box of the repairer.

> **Freeze beats glitch, and honesty beats both.**

Of those three, this tool is the third. It doesn't fix and it doesn't paper over. It tells
you what happened and where.

---

## Usage

```
lossmap <video> [options]

  --full              Decode the WHOLE file instead of a short sample.
                      Slower, and the only way to see damage in the MIDDLE:
                      a short sample skips it by construction.
  --map <file>        Cloner rescue map (ddrescue format, decimal or hex).
                      With it, loss is reported in SECONDS of playback.
  --map-origin <n>    Where the image starts on the disk.
                      Default: deduced from the map's lowest offset.
  --at <n>            Offset of this video INSIDE the image, if carved from one.
  --json              JSON output instead of text.
  --quiet             Verdict only.
```

**Exit codes:** `0` plays clean · `1` plays with damage · `2` could not open · `3` usage error.

### Examples

```bash
# Does this file actually play, all the way through?
lossmap clip.mp4 --full

# What did the failed sectors cost me, in playback time?
lossmap clip.mp4 --full --map disk.map --at 4294967296

# Machine-readable, for a pipeline
lossmap clip.mp4 --full --map disk.map --json
```

### Sample output

```
P2_zeros_20x.MP4
  frames  : 912 declared · 869 decoded · 43 with errors
  scope   : the WHOLE file
  bad     : 8032020 bytes the drive could not return

  LOST HERE:
    0:01.001    .. 0:03.003       897024 B  video
    0:03.670    .. 0:03.879       606208 B  video
    0:04.880    .. 0:05.005       806912 B  video
    ...

PLAYS WITH DAMAGE
```

---

## What it refuses to do

These are design decisions, not gaps:

- **It never says "clean" with errors inside.** "Clean" is an absolute claim. One broken
  frame is not clean, and the verdict says so — separately from whether the damage is bad
  enough to be alarming.
- **It never guesses a timestamp.** If a container doesn't give byte positions for its
  packets, it says *"there is unreadable data in this file but I cannot place it in time"*
  instead of interpolating. A plausible, invented time on a broken video is exactly the kind
  of confident wrong answer this tool exists to avoid.
- **A map it cannot parse is not a clean map.** Zero bad ranges from a file that isn't a
  rescue map looks identical to a genuinely undamaged drive. It refuses to report the second
  as the first.
- **It distinguishes "I couldn't open this" from "the drive gave nothing".** The first is a
  failure of the tool; the second is a finding about the disk. Conflating them turns a
  configuration error into a false confirmation of damage.
- **It tells you the scope of its own answer.** A short-sample verdict is labelled as a
  short sample, every time, because a sample is not a verdict.

---

## Building

Needs a C++17 compiler and FFmpeg (libavformat, libavcodec, libavutil).

```bash
make lossmap-60      # links the project's local static FFmpeg
make lossmap         # links the system's shared FFmpeg
```

The object list in the makefile is short on purpose and should stay short:
`lossmap_main`, `verify`, `census`, `mp4meta`, `file`, `common`. If a repairer object ever
needs to be added there, the separation has broken and that's worth investigating rather
than papering over by lengthening the list.

## Licence

GPL-2.0-or-later. It descends from [untrunc](https://github.com/ponchio/untrunc) by Federico
Ponchio, whose headers read *"either version 2 or its successor"*.

Being GPL is what makes the decode step possible at all: FFmpeg's licence is compatible
here, where a permissively-licensed project has to choose between MIT and being able to
decode anything.
