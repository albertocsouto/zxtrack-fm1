# Plan

**Objetivo:** componer en el FM-1 una canción multipista que suene igual en un ZX Spectrum real.

**Principio:** el FM-1 no imita al AY. Ejecuta el mismo reproductor Z80 que va en la cinta, sobre un Z80 y un AY emulados.

## Estado

| Parte | Estado |
| --- | --- |
| Núcleo (Z80, AY en enteros, Spectrum 128K/48K) | hecho; el reproductor coincide escritura a escritura con el modelo de referencia |
| Reproductores Z80: AY, beeper 48K, AY + beeper | hechos; afinación a ±3 cents |
| Exportar: `.tap` y señal de cinta | hecho; la cinta se decodifica byte a byte |
| Módulo de fm1-dock (`fm1/zxtrack`) | hecho; probado en fakedock y fm1-emu |
| Firmware propio (`fw/`, Dinghy 0.6.1, `FM-1_1982`) | hecho; probado en fm1-emu, también con el chip de flash nuevo |
| Web con el FM-1 emulado y manual | hecha |
| FM-1 real | sin probar |
| Spectrum real | sin probar |

El formato de canción es propio (ZXS0). PT3 queda para más adelante.

## Siguiente

1. Medir el chip y hacer una copia completa del FM-1 con M-Flasher.
2. Instalar el firmware en el FM-1 cuando `tools/fm1_preflight.py check` dé el visto bueno.
3. Hacer el ciclo que pide The Firmware Hub: instalar desde V15 y desde otro firmware, y volver a salir.
4. Publicarlo en la Hub.
5. Probar un `.tap` en un Spectrum real.

## Riesgos

- **Chip de flash nuevo (UC25HQ80).** Un firmware que no lo reconoce deja el FM-1 sin guardar y sin poder actualizar. El nuestro lo acepta, pero solo se ha probado en el emulador.
- **USB.** Un módulo de fm1-dock no puede mandar ficheros al ordenador. Las canciones salen por cinta.
