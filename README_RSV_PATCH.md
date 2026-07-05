# RSV patch notes

This patch focuses on `src/rsv.cpp`.

## What changed

- Added stronger `rtmd` block detection and validation.
- Added short-range resync if the estimated next GOP start drifts.
- Reduced dependence on the fixed `500 KB` search offset for the next `rtmd` block.
- Added safer handling for tail GOPs where the next `rtmd` block is missing from the current buffer.
- Added diagnostics for:
  - suspicious GOPs
  - frame-count mismatches
  - resync events
  - tail GOPs without a validated next `rtmd`
  - skipped/partial audio
  - assumed audio tail cases
- Added a final summary with GOP range and recovery-quality indicators.

## How to run

Example:

```bash
./untrunc -v -rsv-ben reference_ok.mp4 broken_file.RSV
```

For more detailed logs:

```bash
./untrunc -vv -rsv-ben reference_ok.mp4 broken_file.RSV
```

The repaired file will be written next to the input with the normal `_fixed` suffix unless you also use `-dst`.

## Build notes

This project needs FFmpeg development headers and libraries.

Typical Linux command after dependencies are installed:

```bash
make -j$(nproc)
```

If the system does not provide shared FFmpeg headers in the expected location, adapt the include/library paths or use the project-specific FFmpeg build flow from the Makefile.
