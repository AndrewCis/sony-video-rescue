# Sony Video Rescue

**Forensic recovery for damaged camera video — built on top of [untrunc](https://github.com/anthwlock/untrunc).**

It recovers playable video from files that are truncated, have a destroyed index, or were
partially overwritten, and it carves clips straight out of raw disk and card images where
the videos were deleted and partly written over. Then it tells you, honestly, what was lost.

> **Freeze beats glitch, and honesty beats both.**
> Better a frozen frame than garbage on screen; better a true damage report than pretend magic.

C++17 · FFmpeg 6.0 (static) · Qt 6 GUI · Windows · GPL-2.0-or-later

> **Español:** la documentación completa del proyecto está en español y empieza en
> [`LEEME-PRIMERO.md`](LEEME-PRIMERO.md) → [`PROYECTO.md`](PROYECTO.md) →
> [`BITACORA.md`](BITACORA.md) → [`PLAN-v0.5.md`](PLAN-v0.5.md).

---

## What it does

Classic untrunc repairs a file that was cut off at the end, given a healthy reference clip
from the same camera. This fork goes after the cases that break it:

| Damage | What the tool does |
| --- | --- |
| **Truncated** recording (`.RSV` left by a camera that lost power) | Rebuilds the index from the media itself and re-synchronizes after irregularities instead of stopping at the first one. |
| **Overwritten regions** inside a file (zeros, text, another video) | Skips what cannot be trusted, validates frames with a real decoder, and freezes the timeline over the gap instead of showing corrupted pictures. Audio over a hole becomes silence, not noise. |
| **Destroyed index** (no `moov`) | Walks the H.264 stream itself (`-avc-rebuild`), even when the camera writes no access-unit delimiters. |
| **Deleted clips on a card or disk image** | Scans the raw image for each camera family, builds a census of recordings, and reconstructs each one as its own playable file — merging fragments of the same recording and rejecting interleaved foreign clips by timecode. |
| **A dying disk** | Ranks the unreadable zones by how much *video* each one would unlock (`-recovery-plan`), so you re-read what matters first, and recovers original file names and dates from the file system's directory entries (`-fs-names`). |

**Formats:** Sony XAVC / RSV · MPEG-TS / AVCHD (`.mts`, `.m2ts`, AAC and AC-3 audio) ·
generic MP4/MOV from iPhone, GoPro, DJI and Canon cameras.

**It checks its own work.** Every repair ends with a one-line self-check — frames expected
versus frames recovered, plus a decoded sample to catch the worst case (a file that opens
but plays grey). Each output gets a machine-readable damage report: what was lost, where,
and which time ranges of the clip are affected.

**No reference clip?** Camera profiles (`-profile-save`, `-profile-repair`) and automatic
reference selection (`-ref-auto`, `-repair-auto`) pick a match from a library of healthy
files.

### Measured on real material

- A real USB stick (28.9 GB exFAT): 13 recordings, about 57 minutes, recovered end to end,
  with the audio checked by ear.
- A real rescue of **1,015 videos from a failing hard drive.** Content-guided recovery turned
  an estimated 87 hours of blind re-reading into three targeted commands, and of the
  6,491 MB the drive could not read, only 1,157 MB turned out to fall inside a video.
- On the clips that rescue could not save, `-avc-rebuild` took one from 2.2 MB (0 %) to
  1,767 MB of 4K, verified by decoding the whole file, not a sample.
- The index-free H.264 walker matches the camera's own index sample-for-sample on 381 of
  435 healthy files from several cameras.

## Who it is for

Video editors, camera operators and anyone holding footage that "won't open" — and the
technical people who help them. It is a command-line engine with an optional desktop GUI;
you need a healthy clip from the same camera and recording mode (or a profile library)
for most repairs.

## Usage

```text
# Sony XAVC / RSV
untrunc -n -rsv-ben   <reference.mp4> <damaged_file>    # repair one file
untrunc    -rsv-scan  <image>                           # census of recordings in a disk image
untrunc -n -rsv-carve <reference.mp4> <image>           # rebuild every recording found

# MPEG-TS / AVCHD
untrunc -n -ts-repair <reference.mp4> <file.ts>         # TS -> playable MP4
untrunc -n -ts-carve  <reference.mp4> <image>

# Generic MP4/MOV (iPhone, GoPro, DJI, Canon)
untrunc -n -s -tolerant <reference.mp4> <damaged>       # repair, tolerating internal damage
untrunc    -mp4-scan  <image>                           # census of MP4/MOV in any image
untrunc -n -s -tolerant -mp4-carve <reference> <image>

# Without a reference of your own
untrunc -n -profile-repair <profile_dir> <damaged>
untrunc -repair-auto <dir_of_healthy_clips> <damaged>

# Disk rescue
untrunc -extract -dst <dir> <image>                     # extract with real names and measured damage
untrunc -verify  -dst <dir> <image>                     # is everything there? compares by size
untrunc -recovery-plan [-damage-map <map>] <image>      # what to re-read first, by video unlocked
untrunc -fs-names <image>                               # original names and dates from the file system

# Diagnostics (read-only)
untrunc -check | -check-full | -avc-walk | -fingerprint <file>
```

The full reference of modes and options is in [`README_RSV_PATCH.md`](README_RSV_PATCH.md)
and [`LEEME-PRIMERO.md`](LEEME-PRIMERO.md). The GUI (`gui/`) exposes eleven of these modes,
in light and dark themes, with a map of the damaged medium.

## Building

Built and tested on **Windows only** (MSYS2 + mingw64, FFmpeg 6.0 compiled statically by the
makefile). The upstream makefile, Dockerfile and snap files are kept, but Linux and macOS
builds of this fork have not been verified.

```powershell
.\build.ps1                # engine -> untrunc-60.exe (avoids two make traps on Windows)
gui\build.ps1 -Deploy      # Qt 6 GUI, deployed into dist\
```

Checks:

```powershell
untrunc-60.exe -selftest                                 # ~10,700 adversarial parser inputs, zero crashes
testbed\run-harness.ps1 -Exe <path to untrunc-60.exe>    # seven damaged "patients", byte-identical results
testbed\generic\check-censo.ps1                          # census against known ground truth
testbed\run-fsnames-bench.ps1                            # builds its own exFAT image with a known answer
sh barrido-nal.sh                                        # H.264 walker against every healthy file
```

Test footage is not in the repository (size and privacy); the harnesses generate or point
to their own material.

## How it was made

The code arrived in three layers, measured on the whole repository (about 24,500 lines,
8 Aug 2026):

| Layer | Share | What it added |
| --- | --- | --- |
| untrunc (Federico Ponchio, anthwlock) | ~38 % | The original MP4 repair engine and the first Sony RSV support for truncated files. |
| Juan Cisneros + ChatGPT (Mar–Jul 2026) | ~4 % | Re-synchronization for RSV: a 21.7 GB file rebuilt to 29 min 38 s of 4K. |
| Juan Cisneros + Claude Code (Jul–Aug 2026) | ~58 % | Damage tolerance, decoder validation, timeline freezing, audio rescue, carving, MPEG-TS and generic MP4, camera profiles, self-verification, disk-rescue tools and the Qt GUI. |

Juan directs the project and is the final judge: every repair is checked by his eye and
ear in VLC, because the assistant cannot see pixels or hear audio. Claude Code writes the
code with him, runs the harnesses and records what it learns. [`BITACORA.md`](BITACORA.md)
keeps more than 150 numbered "traps" — non-obvious failures found the hard way, most of
them false data that reads back without raising an error.

## License

This is a fork of untrunc and is distributed under the **GNU General Public License,
version 2 or (at your option) any later version** — see [`COPYING`](COPYING).

- Original untrunc: Copyright © 2010 Federico Ponchio — <https://github.com/ponchio/untrunc>
- Fork this work is based on: anthwlock — <https://github.com/anthwlock/untrunc>
- Modifications in this repository: Copyright © 2026 Juan Cisneros, under the same license.

The upstream README is preserved in [`README.upstream.md`](README.upstream.md).
