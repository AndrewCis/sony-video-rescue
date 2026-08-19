# Sony RSV / overwrite-tolerant recovery — patch notes

This fork extends untrunc with a recovery engine for Sony XAVC material
(RSV recording-in-progress files, finalized MP4s, and raw disk images) —
plus MPEG-TS/AVCHD (`src/rsv_ts.cpp`), generic ISO-BMFF with damage tolerance
(`-tolerant`, `src/mp4carve.cpp`), camera profiles (`src/profile.cpp`) and a
name-aware extractor (`src/extract.cpp`). The Sony engine lives in `src/rsv.cpp`. It repairs files damaged by truncation, lost
indexes, and — the hard case — **partial overwrites**: regions of the file
replaced by zeros, text, or other video.

## Modes

### `-rsv-ben` — repair one damaged file
```bash
untrunc -n -rsv-ben reference_ok.mp4 damaged.RSV
untrunc -n -rsv-ben reference_ok.mp4 damaged.MP4   # finalized MP4s work too
```
The reference must be a healthy clip from the same camera with the same
settings (it does NOT need to be the same recording). Output:
`<name>_fixed-rsvBen.<ext>` plus a machine-readable damage report
`<output>.report.json` (what was lost, where, and the clip time ranges).

### `-rsv-scan` — census of a raw image (no reference needed)
```bash
untrunc -rsv-scan disk_image.bin
```
Scans any blob/disk image for Sony rtmd metadata islands, groups them into
recordings by timecode continuity, flags probable continuations of split
recordings, and writes `<image>.clipmap.json`.

### `-rsv-carve` — reconstruct every recording found in an image
```bash
untrunc -n -rsv-carve reference_ok.mp4 disk_image.bin
```
Runs the census, then reconstructs each recording as its own playable MP4
(`<image>_fixed-rsvBen_clipN.MP4` + report). Fragments of the same
recording separated on disk are merged into ONE file, with the missing
middle shown as frozen frames. Interleaved foreign clips are rejected by
timecode.

### Other flags
- `-rsv-nofill` — disable timeline preservation (old drop behavior), for A/B tests.

## How damage is handled

The guiding principle: **freeze beats glitch, and honesty beats both.**

- **Timeline preservation**: every lost video span after the first valid
  frame is covered by extending the last valid frame (per-sample stts), so
  total duration and A/V sync are preserved; damage at the head of the file
  simply makes the stream start later. Lost audio gets silence pointed at a
  zero run of the file itself (no encoder needed).
- **rtmd timecode continuity**: Sony rtmd packets carry an SMPTE timecode
  (byte 13 = HH, 14 = MM, 15 = SS, u16be@16 = frame field mod fps). Blocks
  that contradict the expected sequence are foreign data and get skipped;
  plausible forward jumps are measured gaps, frozen with frame accuracy.
- **Codec-level validation** (HEVC + H.264): NAL structure, slice counts
  and POC-per-position patterns are seeded from the healthy reference and
  learned from clean GOPs; foreign slices that are bitstream-valid but
  reference the wrong pictures are truncated. A strict libavcodec decode
  pass (AV_EF_EXPLODE) catches payload damage. On truncation one extra
  trailing frame is dropped — the sample containing the damage start
  usually decodes as valid-looking garbage.
- **Audio sanity**: PCM chunks whose bytes look like compressed data
  (foreign video played as audio = full-scale noise) are replaced with
  silence. The tail GOP's audio is taken right after the last video frame
  instead of at file end (which is moov/XML in finalized MP4s).

Known camera assumptions (v1): Sony XAVC layout (rtmd + video + PCM audio
interleave, fixed GOPs with IRAP only at GOP start), one video track,
`twos`/`sowt` 16-bit audio for the noise heuristic.

## Test bed

`testbed/` contains a reproducible synthetic corruption harness:
- `make-patients.ps1` — builds damaged "patients" from a healthy clip
  (zeros / foreign video / text, cluster-aligned, seeded) + GOP map.
- `run-harness.ps1` — runs the repair over all patients and emits a
  comparison table (`results/summary.md|csv`).
- `make-carving-image.ps1` — builds a synthetic disk image with fragments
  of two clips + filler for `-rsv-scan` / `-rsv-carve` testing.
- `make-fsnames-image.ps1` + `run-fsnames-bench.ps1` — build a tiny synthetic
  exFAT image with KNOWN directory entries (one deleted, one with a broken
  checksum, one cluster of look-alike noise) and check `-fs-names` /
  `-names-original` against the known answer. Seconds to run.

## Building (Windows / MSYS2)

```bash
MSYSTEM=MINGW64 bash -lc "cd /c/work/untrunc-master && make untrunc-60 -j8"
```
Requires the FFmpeg 6.0 source tree in `ffmpeg-6.0/` (the makefile
downloads and configures it — decoders only, no encoders needed).

## Original file names and dates (v0.5)

A carved clip has no name: the file name was never inside the video. Neither
Sony nor Canon store their own file name — the header has make, model and
`©too`, nothing else. The `cNNNN` tag the library uses today is the **census
index**, not a camera number.

The name does survive, in the filesystem's **directory entries**, which stay on
disk after a delete or a format even though the tree that linked them is gone.

```bash
untrunc -n -fs-names <image>            # writes <image>.fsnames.csv
  -fs-geom <file>       read the boot sector from another file (a clone split in two)
  -map-origin <bytes>   where the image starts on the disk
  -range <A:B>          scan only this span

untrunc -n -names-original -dst <dir> -extract <image>
  -fs-map <csv>         explicit map; omitted, it picks up <image>.fsnames.csv
  -no-dates             do NOT stamp the recording date on the output files
```

Two details that make or break it:

- **The checksum is the discriminator, not the byte pattern.** Over hundreds of
  GB of compressed video the `0x85`/`0xC0`/`0xC1` triple shows up by chance all
  the time; the 16-bit set checksum lets through 1 in 65536 of those.
- **Deleting clears the in-use bit of every entry type and does NOT recompute
  the checksum.** Verify it as-is and every deleted entry fails — and deleted is
  exactly what we are looking for. The bit has to be restored before summing.

Matching to the census requires **exact offset AND exact size**. Where there is
no entry, the descriptive name is used: a camera-looking name invented from the
census index would be plausible and wrong.
