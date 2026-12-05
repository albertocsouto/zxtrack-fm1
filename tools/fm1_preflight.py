#!/usr/bin/env python3
"""fm1_preflight: before flashing an FM-1, find out what could go wrong, and refuse to flash while anything is open.

  tools/fm1_preflight.py package PKG.fwsc [--json] [--require-every-fm1]
      What a package carries, read offline: its model, its integrity, the flash chips its firmware and its update
      loader accept (the loader decompressed first: it is LZ4 in the package), and the newer panel's setup.
      --require-every-fm1: exit 1 unless the program and the loader accept both chips and the panel table is there
      (what a release of our own must pass: make firmware)
  tools/fm1_preflight.py device [--port NAME] [--record DIR]
      The connected FM-1, read only: its model and the firmware it runs, over MIDI. The flash chip and a verified
      full backup come from M-Flasher (download mode); until then the record says "not measured".
  tools/fm1_preflight.py check PKG.fwsc [--port NAME] [--record DIR] [--accept-untested]
      GO or NO-GO for flashing that package on the FM-1 connected now. Exit 0 only for GO.

Why each rule (late 2026: FM-1s sold since autumn carry a UC25HQ80 flash, JEDEC 0xB36014, and often another panel):
  * firmwares that compare the flash's JEDEC id with 0x856014 only keep saves in RAM, and their update loader refuses
    to run, so the unit can neither save nor take another firmware (Felucca 1.8.1 #320/#324, x0x 1.2.0, GR!MM, ...);
  * firmwares that set up the ST7789V panel the minimal way show a washed-out or blank screen on the newer panels
    (Felucca #339): M-VAVE's own table, with both gamma curves, fixes it;
  * nobody may have run a package on the newer chip yet (fm1-dock 1.0.1's README says so): a field report is needed;
  * the way back is a full backup of this unit, read through the chip's ROM download mode (M-Flasher).
How support is read: the firmware compares the JEDEC id with 32-bit constants, so the decrypted app (the app area,
SFC with the chip key) and the decompressed update loader are searched for them, as FM1-Switch 1.4.1 does for the
app. A constant shows the check accepts the chip; it does not show the firmware works on it: hence the field rule.
"""
import argparse
import datetime
import hashlib
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "deps" / "fm1-dock" / "tools"))
import fm1_install as fi  # noqa: E402  (fm1-dock's installer: the package format, the MIDI identity, the install)
import lz4blk  # noqa: E402            (fm1-dock's LZ4 block codec: its update loader is packed with it)

CHIPS = {"856014": "Puya P25Q80, el chip original", "B36014": "UCUN UC25HQ80, el de las unidades nuevas"}
NEEDLE = {jedec: int(jedec, 16).to_bytes(4, "little") for jedec in CHIPS}
GAMMA = bytes.fromhex("d00d140b0b073a4450081313 2d32".replace(" ", ""))   # M-VAVE's PVGAMCTRL / NVGAMCTRL values
KNOWN_ROUTES = {"FM-1_015": "el firmware oficial V15: desde él se ha instalado firmware de la comunidad en unidades "
                            "con el chip nuevo (notas de Felucca 1.8.2)"}
EVIDENCE = Path(__file__).with_name("fm1_evidence.json")
RELEASE_SUMS = [ROOT / "deps" / "fm1-dock-release" / "SHA256SUMS"]
RECORD_DIR = ROOT / "backups" / "fm1"
FLASH_SIZE = 1 << 20


def crc16(d, c=0):
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
        c &= 0xFFFF
    return c


def chip_key(flash):
    """the chip key from the boot area's isd_config.ini (fm1-dock tools/tryit.py's chip_key); None: none"""
    u16 = lambda b, o: int.from_bytes(b[o:o + 2], "little")  # noqa: E731
    u32 = lambda b, o: int.from_bytes(b[o:o + 4], "little")  # noqa: E731
    for off in range(32, 0x400, 32):
        e = fi._dec(flash[off:off + 32])
        if fi._crc16(e[2:32]) != u16(e, 0):
            return None
        if e[16:31] != b"isd_config.ini\0":
            if u16(e, 14):
                return None
            continue
        blob = flash[u32(e, 4):u32(e, 4) + 34]
        if len(blob) < 34 or fi._crc16(blob[:32]) != u16(blob, 32):
            return None
        s = sum(blob[:16]) & 0xFF
        s = 0xAA if s >= 0xE0 else 0x55 if s <= 0x10 else s
        return sum(1 << i for i in range(16) if (blob[16 + i] ^ blob[15 - i]) < s)
    return None


def unpack_loader(ota):
    """the update loader's image from its package file (fm1-dock tools/build.py ldr_wrap: an outer and an inner 32-byte
    head, then blocks of [clen u32][dlen u32][LZ4 block]), checked against the inner head's CRC; None: not that format"""
    if len(ota) < 64:
        return None
    _, dcrc, ilen = struct.unpack_from("<HHI", ota, 32)
    o, img = 64, bytearray()
    try:
        while o + 8 <= len(ota) and len(img) < ilen:
            clen, dlen = struct.unpack_from("<II", ota, o)
            o += 8
            block = lz4blk.decompress(ota[o:o + clen])
            if len(block) != dlen:
                return None
            img += block
            o += clen
    except Exception:  # (anything malformed: not this format)
        return None
    return bytes(img) if len(img) == ilen and crc16(img) == dcrc else None


def known_sha(sha):
    for f in RELEASE_SUMS:
        if f.exists():
            for line in f.read_text().splitlines():
                p = line.split()
                if len(p) == 2 and p[0] == sha:
                    return f"{Path(p[1]).name} publicado ({f.relative_to(ROOT)})"
    return None


def analyse(path):
    """everything the package says about itself, as a dict (no device needed)"""
    raw = Path(path).read_bytes()
    r = {"file": str(path), "sha256": hashlib.sha256(raw).hexdigest(), "problems": []}
    r["release"] = known_sha(r["sha256"])
    try:
        r["identity"] = fi.product_of(raw)
    except fi.InstallError as e:
        r["problems"].append(str(e))
        return r
    r["model"] = r["identity"].rsplit("_", 1)[0]
    image = fi.logical_image(raw)
    r["damage"] = fi.package_damage(image)
    files = fi.package_files(image)
    r["files"] = [{"type": t, "size": s} for t, _, s, *_ in files]
    app = loader = None
    flash = next((image[a:a + s] for t, a, s, *_ in files if t == 0), None)
    if flash is None:
        r["problems"].append("el paquete no trae imagen de flash")
    else:
        key = chip_key(flash)
        r["chip_key"] = None if key is None else f"{key:#06x}"
        if key is None:
            r["problems"].append("no se encuentra la clave del chip (isd_config.ini)")
        else:
            app = fi._sfc(flash[0x4000:], 0, key)
            if app[16:30] != b"app_area_head\0":
                r["problems"].append("el área del programa no se descifra con esa clave")
                app = None
    ota = next((image[a:a + s] for t, a, s, *_ in files if t == 100), None)
    if ota is None:
        r["problems"].append("el paquete no trae actualizador (fichero tipo 100)")
    else:
        loader = unpack_loader(ota)
        r["loader_packed"] = loader is not None
        if loader is None:        # (another firmware's loader, not LZ4-wrapped: searched as it comes)
            loader = ota
    r["accepts"] = {
        "app": None if app is None else {j: app.count(n) for j, n in NEEDLE.items()},
        "loader": None if loader is None else {j: loader.count(n) for j, n in NEEDLE.items()},
    }
    r["panel_table"] = None if app is None else app.count(GAMMA)
    return r


def stance(counts, jedec):
    """how a part (program or updater) treats a chip, from the constants found: 'yes' (its id is there), 'no' (only
    the other chip's id: it checks and refuses this one), 'nocheck' (no id at all: it does not check by constant),
    None (not readable)"""
    if counts is None:
        return None
    if counts[jedec]:
        return "yes"
    return "no" if any(counts.values()) else "nocheck"


def evidence(sha, jedec):
    if not EVIDENCE.exists():
        return None
    e = json.loads(EVIDENCE.read_text()).get("packages", {}).get(sha, {})
    return e.get("chips", {}).get(jedec)


# ------------------------------------------------------------------------------------------------- reports ---

STANCE = {"yes": "sí", "no": "NO: solo conoce el otro chip", "nocheck": "no lo comprueba (no hay ninguna constante)", None: "?"}


def print_package(r):
    print(f"Paquete: {r['file']}")
    print(f"  SHA-256        {r['sha256']}" + (f"\n                 = {r['release']}" if r.get("release") else ""))
    for p in r["problems"]:
        print(f"  problema       {p}")
    if "identity" not in r:
        return
    print(f"  identidad      {r['identity']} (modelo {r['model']})")
    print(f"  integridad     {'OK: cabecera, lista de ficheros y CRC de cada uno' if not r['damage'] else 'DAÑADO: ' + r['damage']}")
    print(f"  clave del chip {r.get('chip_key')}")
    print("  chips de flash que acepta")
    for jedec, what in CHIPS.items():
        print(f"    {jedec} ({what})")
        print(f"      programa       {STANCE[stance(r['accepts']['app'], jedec)]}")
        print(f"      actualizador   {STANCE[stance(r['accepts']['loader'], jedec)]}"
              + ("  (descomprimido y comprobado con su CRC)" if r.get("loader_packed") else "  (tal cual: no es el formato LZ4 de fm1-dock)"))
    t = r["panel_table"]
    print(f"  pantalla nueva {'?' if t is None else ('sí: la tabla completa de M-VAVE (curvas gamma)' if t else 'no se encuentra la tabla de M-VAVE')}")


def read_identity(port):
    """the connected FM-1's identity over MIDI (fm1_install's handshake: a query, nothing written)"""
    try:
        backend = fi.MidoBackend()
    except ImportError:
        raise SystemExit("hace falta mido y python-rtmidi: uv run --with mido --with python-rtmidi python tools/fm1_preflight.py ...")
    up = fi.Updater(backend, port)
    dev = up.find()
    if not dev:
        return None
    dev.link.close()
    return {"identity": dev.id.text, "model": dev.id.model, "loader_mode": dev.id.loader, "port": dev.name}


def load_record(rdir):
    f = Path(rdir) / "device.json"
    return json.loads(f.read_text()) if f.exists() else None


def cmd_device(a):
    dev = read_identity(a.port)
    if not dev:
        print("No se encuentra ningún FM-1 por MIDI (¿enchufado con un cable de datos? ¿otro programa lo tiene abierto?)")
        return 3
    print(f"Aparato: {dev['identity']} en el puerto {dev['port']}" + ("  (EN MODO ACTUALIZACIÓN: hay una instalación a medias)" if dev["loader_mode"] else ""))
    print(f"  ruta de instalación: {KNOWN_ROUTES.get(dev['identity'], 'firmware sin ruta conocida hacia otro')}")
    rec = load_record(a.record) or {}
    rec.update({"identity": dev["identity"], "model": dev["model"], "read_at": datetime.datetime.now().isoformat(timespec="seconds")})
    rec.setdefault("jedec", None)
    rec.setdefault("backup", None)
    Path(a.record).mkdir(parents=True, exist_ok=True)
    (Path(a.record) / "device.json").write_text(json.dumps(rec, indent=1) + "\n")
    print(f"  chip de flash: {rec['jedec'] or 'sin medir (necesita M-Flasher: modo descarga)'}")
    print(f"  copia completa: {rec['backup']['file'] if rec['backup'] else 'ninguna'}")
    print(f"  (guardado en {Path(a.record) / 'device.json'})")
    return 0


def chip_rules(pkg, jedec, accept_untested):
    """[(ok, text)] for this package on a unit with this flash chip"""
    out = []
    add = lambda ok, t: out.append((ok, t))  # noqa: E731
    ev = evidence(pkg["sha256"], jedec)
    app, upd = stance(pkg["accepts"]["app"], jedec), stance(pkg["accepts"]["loader"], jedec)
    if app == "yes":
        add(True, f"el programa del paquete acepta el chip {jedec}")
    elif app == "no":
        add(False, f"el programa solo conoce el otro chip: con el {jedec} no guardaría nada y su actualizador interno "
                   "no arrancaría, así que no podrías instalar otro firmware desde él")
    elif ev:
        add(True, f"el programa no comprueba el chip, y hay pruebas de que funciona con el {jedec}")
    else:
        add(False, f"el programa no comprueba el chip por constante: no se sabe cómo se porta con el {jedec}")
    if upd == "no":
        add(False, f"el actualizador del paquete rechazaría el chip {jedec}: la instalación se pararía sin escribir nada")
    elif upd is None:
        add(False, "el actualizador del paquete no se puede leer")
    else:
        add(True, "el actualizador del paquete " + ("acepta el chip " + jedec if upd == "yes" else "no comprueba el chip: no la bloquea"))
    if jedec == "B36014":
        ok = bool(pkg["panel_table"]) or bool(ev)
        add(ok, "pantalla: trae la configuración de M-VAVE para el panel nuevo" if pkg["panel_table"] else
            "pantalla: sin la tabla de M-VAVE, pero hay pruebas de que se ve bien" if ev else
            "pantalla: no trae la configuración de M-VAVE; en el panel nuevo puede verse lavada o en blanco")
    if ev:
        add(True, f"probado en hardware con este chip: {ev}")
    else:
        add(accept_untested, f"nadie ha informado de este paquete funcionando en un FM-1 con el chip {jedec}"
            + (" (lo aceptas tú con --accept-untested)" if accept_untested else ""))
    return out


def rules(pkg, dev, rec, accept_untested):
    """[(ok, text)]: every rule, in order"""
    out = []
    add = lambda ok, t: out.append((ok, t))  # noqa: E731
    add(not pkg["problems"] and not pkg.get("damage"), "paquete íntegro" if not pkg["problems"] and not pkg.get("damage")
        else "paquete con problemas: " + "; ".join(pkg["problems"] + ([pkg["damage"]] if pkg.get("damage") else [])))
    if dev is None:
        add(False, "no hay ningún FM-1 conectado por MIDI: sin aparato no se comprueba nada más")
        return out
    if dev["loader_mode"]:
        add(False, f"el aparato está en modo actualización ({dev['identity']}): una instalación quedó a medias")
    add(pkg.get("model") == dev["model"], f"modelo: el paquete es para {pkg.get('model')} y el aparato es {dev['model']}")
    route = KNOWN_ROUTES.get(dev["identity"]) or (f"el mismo firmware que el paquete ({dev['identity']}): su propio actualizador"
                                                  if dev["identity"] == pkg.get("identity") else None)
    add(route is not None, f"ruta de instalación desde {dev['identity']}: " + (route or "sin probar; vuelve antes a V15 con M-Flasher"))
    jedec = (rec or {}).get("jedec")
    if not rec or rec.get("identity") != dev["identity"]:
        add(False, "no hay medidas de este aparato con el firmware que tiene ahora: ejecuta 'device' (y M-Flasher)")
        return out
    add(jedec in CHIPS, f"chip de flash: {jedec} ({CHIPS[jedec]})" if jedec in CHIPS else
        f"chip de flash {'sin medir' if not jedec else 'desconocido: ' + jedec}: hace falta leerlo en modo descarga (M-Flasher)")
    if jedec in CHIPS:
        out += chip_rules(pkg, jedec, accept_untested)
    b = rec.get("backup")
    ok_b, why = False, "no hay copia completa de este aparato"
    if b:
        f = Path(b["file"])
        if not f.exists():
            why = f"la copia {f} ya no está"
        elif f.stat().st_size != FLASH_SIZE:
            why = f"la copia {f} no ocupa 1 MiB"
        elif hashlib.sha256(f.read_bytes()).hexdigest() != b["sha256"]:
            why = f"la copia {f} no coincide con su SHA-256"
        elif b.get("identity") != dev["identity"]:
            why = f"la copia se hizo con {b.get('identity')} y el aparato tiene ahora {dev['identity']}"
        else:
            ok_b, why = True, f"copia completa verificada: {f}"
    add(ok_b, why)
    return out


def cmd_check(a):
    pkg = analyse(a.package)
    dev = read_identity(a.port)
    rec = load_record(a.record)
    res = rules(pkg, dev, rec, a.accept_untested)
    print(f"Comprobación: {Path(a.package).name}" + (f" en el FM-1 {dev['identity']}" if dev else ""))
    for ok, t in res:
        print(f"  {'✓' if ok else '✗'} {t}")
    bad = sum(1 for ok, _ in res if not ok)
    print()
    print("VEREDICTO: se puede flashear" if not bad else
          f"VEREDICTO: NO SE FLASHEA ({bad} {'punto' if bad == 1 else 'puntos'} sin resolver)")
    return 0 if not bad else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("package", help="analyse a .fwsc offline")
    p.add_argument("package")
    p.add_argument("--json", action="store_true")
    p.add_argument("--require-every-fm1", action="store_true",
                   help="fail unless the program and the loader accept both flash chips and the newer panel's table is there")
    for name in ("device", "check"):
        p = sub.add_parser(name)
        if name == "check":
            p.add_argument("package")
            p.add_argument("--accept-untested", action="store_true",
                           help="accept a package nobody has reported working on this flash chip")
        p.add_argument("--port", metavar="NAME", help="MIDI port (part of its name)")
        p.add_argument("--record", default=str(RECORD_DIR), metavar="DIR", help=f"where the device's record and backups go ({RECORD_DIR.relative_to(ROOT)})")
    a = ap.parse_args(argv)
    if a.cmd == "package":
        r = analyse(a.package)
        if a.json:
            print(json.dumps(r, indent=1))
        else:
            print_package(r)
        bad = bool(r["problems"] or r.get("damage"))
        if a.require_every_fm1 and not bad:
            miss = [f"{part} {j}" for part, key in (("programa", "app"), ("actualizador", "loader"))
                    for j in CHIPS if stance(r["accepts"][key], j) != "yes"]
            if not r["panel_table"]:
                miss.append("tabla del panel nuevo")
            if miss:
                print("FALTA para todo FM-1: " + ", ".join(miss))
                bad = True
            else:
                print("OK para todo FM-1: los dos chips (programa y actualizador) y el panel nuevo")
        return 1 if bad else 0
    return cmd_device(a) if a.cmd == "device" else cmd_check(a)


if __name__ == "__main__":
    sys.exit(main())
