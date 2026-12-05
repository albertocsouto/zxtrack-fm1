# ZX TRACK firmware

ZX TRACK as a firmware of its own for the M-VAVE FM-1. Identity `FM-1_1982`. Tested in fm1-emu only.

A fork of [Dinghy](https://github.com/zvenson/dinghy) 0.6.1, changed on 2026-11-30. The update loader, the USB rescue (OCT− at power-on), both flash chips and the newer screen are Dinghy's, unchanged. ZX TRACK adds:

- `firmware/src/zxtrack_fw.c`: runs `../fm1/zxtrack/zxtrack.c`, the same source as the fm1-dock module.
- `tools/build.py`: builds the tracker and `../core/`, with ZX TRACK's identity.
- `firmware/app.ld`: puts the tracker's buffers in the pool.

## Build

From the repository root: `make firmware` → `build/zxtrack.fwsc`. The build fails if the package stops accepting either flash chip or loses the newer screen's setup.

## License

GPL-3.0-only. The platform is Felucca's (Leo Kuroshita, Hügelton Instruments), with SLOOP's changes (isod89), Dinghy by zvenson and the SMK-37 layer by M. Geisler; see [LICENSING.md](LICENSING.md).
