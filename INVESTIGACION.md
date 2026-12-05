# Investigación

Notas de referencia sobre el FM-1, revisadas el 2026-11-28.

## El hardware

| Pieza | Dato |
| --- | --- |
| Procesador | JieLi AC791N (WL82), núcleo pi32v2, 2 núcleos a 240 MHz, sin FPU |
| Flash | 1 MiB NOR, ejecución en sitio en `0x02000000`. Dos chips según la unidad: Puya P25Q80 (`0x856014`) y UC25HQ80 (`0xB36014`, desde otoño de 2026) |
| Pantalla | 240×240, RGB565, por SPI. Las unidades nuevas llevan otro panel |
| Entradas | 27 teclas, 14 botones, 7 encoders, potenciómetro MASTER |
| Audio y MIDI | DAC a 44,1 kHz; USB-MIDI y audio USB, MIDI por TRS, BLE |

Los primeros 16 KiB de la flash (arranque y configuración) no se tocan nunca.

## Instalar y recuperar

- **Instalar:** el firmware en marcha recibe un `.fwsc` por SysEx sobre USB-MIDI, arranca el actualizador del paquete y este escribe la flash. Es el protocolo de M-UPGRADE, que usan los instaladores web y `fm1_install.py`.
- **Volver al oficial:** V15 está en [`m-vave/fm1_open`](https://github.com/m-vave/fm1_open), y The Firmware Hub lo instala con un clic.
- **Recuperar:** el chip tiene un modo de descarga en ROM (`WL80UBOOT`) que ningún firmware borra. Desde ahí se recupera con M-Flasher, MvaveFM1Unbricker o FM-1 Transporter.

## Proyectos relacionados

| Proyecto | Qué es | Diferencia con ZX TRACK |
| --- | --- | --- |
| [Chipbox](https://github.com/pbarilla/chipbox) | groovebox con voces AY y beeper | imita el carácter del chip, no lo emula por registros; no exporta a Spectrum |
| [FM-1 ZX](https://github.com/okulik/fm1-zx) | emulador de Spectrum 48K para jugar | no es para componer; de ahí viene redcode/Z80 |

En el ordenador, las referencias son Vortex Tracker II y Arkos (AY), Beepola y 1tracker (beeper) y Furnace (los dos).

## Fuentes

- Ingeniería inversa: [AL-255/FM-1-RE](https://github.com/AL-255/FM-1-RE)
- [fm1-dock](https://github.com/joakimeriksson/fm1-dock) y [fm1-emu](https://github.com/joakimeriksson/fm1-emu)
- [Dinghy](https://github.com/zvenson/dinghy), [Felucca](https://github.com/hugelton/Felucca), [fm1-base](https://github.com/charlesvestal/fm1-base)
- Firmwares y rescate: [The Firmware Hub](https://thefirmwarehub.com/), [M-Flasher](https://github.com/jvitkauskas/m-flasher), [FM-1 Transporter](https://github.com/kurogedelic/FM-1-transporter)
- Lista de la comunidad: [awesome-fm-1](https://github.com/cicloid/awesome-fm-1)
