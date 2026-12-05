# ZX TRACK

Tracker de música de ZX Spectrum para el M-VAVE FM-1. Compones en el FM-1 y la canción suena igual en un Spectrum real: el FM-1 ejecuta el mismo reproductor Z80 que va en la cinta.

- **Pruébalo en el navegador:** https://albertocsouto.github.io/zxtrack-fm1/
- **Manual:** [Tu primera composición, paso a paso](https://albertocsouto.github.io/zxtrack-fm1/manual.html)

**Estado:** probado solo en el emulador fm1-emu; aún no en un FM-1 ni en un Spectrum reales.

## Qué hay

| | |
| --- | --- |
| `core/` | AY-3-8910, Spectrum 128K/48K mínimo, cinta y formato de canción |
| `player/` | los reproductores Z80: AY, beeper 48K y los dos juntos |
| `fm1/zxtrack/` | el tracker, como módulo de fm1-dock |
| `fw/` | el tracker como firmware propio, sobre Dinghy 0.6.1 (`FM-1_1982`) |
| `web/` | la web: el FM-1 emulado y el manual |
| `tools/`, `host/` | ensamblador, compilador de canciones, comprobación previa, `zxtool`, `fakedock` |

## Compilar

Hace falta un compilador de C, Python 3 y, para el módulo y el firmware, Docker.

```sh
tools/get_deps.sh           # dependencias en deps/
make && make test           # reproductores, demo (.wav, .tap) y pruebas
tools/get_deps.sh --jieli   # toolchain de JieLi
make fm1                    # módulo: build/zxtrack.dock
make firmware               # firmware: build/zxtrack.fwsc
make serve                  # la web en http://localhost:8642
```

## Antes de flashear

`tools/fm1_preflight.py check build/zxtrack.fwsc` solo da el visto bueno con el chip de flash medido, una copia completa del aparato y una prueba de que ese paquete funciona con ese chip. Instalar firmware es bajo tu responsabilidad.

## Licencia

GPL-3.0-only ([LICENSE](LICENSE)). Incluye o usa:
- `fw/`: un fork de [Dinghy](https://github.com/zvenson/dinghy) (GPL-3.0).
- `hb_module.h`: de [fm1-dock](https://github.com/joakimeriksson/fm1-dock) (GPL-3.0).
- El Z80: [redcode/Z80](https://github.com/redcode/Z80) (LGPL-3.0).
- La web lleva además [fm1-emu](https://github.com/joakimeriksson/fm1-emu) (MIT).
