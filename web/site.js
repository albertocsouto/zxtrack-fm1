// The emulator on this page: fm1-emu's page (emu/, a copy of its web/) as a try-out, the way fm1-dock's catalog
// does "Try it": fm1-dock 1.0.1 (emu/firmwares.json's only entry) with tryit/zxtrack.flash laid over its flash
// (ZX TRACK deployed) and tryit/zxtrack.txt played into its DIN jack (SELECT ZXTRACK). fm1-emu tells this page how
// it goes with postMessage, from this origin only.
const frame = document.getElementById("emu");
const say = document.getElementById("say");

const TEXT = {
  loading: "Cargando el emulador, fm1-dock 1.0.1 y ZX TRACK…",
  booting: "Arrancando el FM-1 y abriendo ZX TRACK…",
  playing: "Listo. Haz clic en el panel y pulsa Espacio para oír la demo.",
  start: "Pulsa Start en el emulador: el navegador pide un clic antes de dejar que suene.",
  error: "No ha podido arrancar",
};

function emulatorUrl() {
  const u = new URL("emu/", location.href);
  u.searchParams.set("embed", "1");
  u.searchParams.set("fw", "zxtrack");
  u.searchParams.set("flash", "../tryit/zxtrack.flash");
  u.searchParams.set("script", "../tryit/zxtrack.txt");
  return u.href;
}

function show(state, text = "") {
  say.dataset.state = state;
  say.textContent = TEXT[state] + (state === "error" && text ? `: ${text}` : "");
}

addEventListener("message", (e) => {
  const d = e.data;
  if (e.origin !== location.origin || e.source !== frame.contentWindow) return;
  if (!d || d.source !== "fm1-emu" || d.type !== "tryout" || !(d.state in TEXT)) return;
  show(d.state, typeof d.text === "string" ? d.text.slice(0, 300) : "");
});

document.getElementById("again").addEventListener("click", () => {
  show("loading");
  frame.src = emulatorUrl();
});

// MIDI in: the emulator has its own selector (fm1-emu's "MIDI in"), under the panel where the window cuts it off. The
// button sets it to all inputs, as a visitor picking it would (it is this page's origin), and this page listens too,
// to show what comes in: which inputs there are and the last messages.
const midiBtn = document.getElementById("midi-btn");
const midiSay = document.getElementById("midi-say");
const NOTE = ["C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"];
let midi = null;
const recent = [];

function describe(d) {
  const st = d[0] & 0xf0, ch = (d[0] & 0x0f) + 1;
  if (st === 0x90 && d[2] > 0) return `nota ${NOTE[d[1] % 12]}${Math.floor(d[1] / 12) - 1} vel ${d[2]} (canal ${ch})`;
  if (st === 0x80 || st === 0x90) return null;                    // (note off: not worth a line)
  if (st === 0xb0) return `CC ${d[1]} = ${d[2]} (canal ${ch})`;
  if (st === 0xe0) return `pitch bend ${((d[2] << 7) | d[1]) - 8192}`;
  if (st === 0xc0) return `programa ${d[1] + 1}`;
  if (st === 0xd0) return `aftertouch ${d[1]}`;
  if (st === 0xa0) return null;                                    // (poly aftertouch: a stream while a key is held)
  if (d[0] === 0xf0) return `SysEx de ${d.length} bytes`;
  return null;
}

function midiStatus() {
  const names = midi ? [...midi.inputs.values()].map((i) => i.name) : [];
  const esc = (t) => t.replace(/[<>&"]/g, (c) => ({ "<": "&lt;", ">": "&gt;", "&": "&amp;", '"': "&quot;" })[c]);
  const head = names.length ? `MIDI: ${names.map((n) => `<b>${esc(n)}</b>`).join(", ")} → el FM-1 emulado`
    : "MIDI: no hay ningún dispositivo conectado";
  midiSay.innerHTML = head + (recent.length ? ` · ${recent.join(" · ")}` : "");
}

function heard(e) {
  const t = describe(e.data);
  if (!t) return;
  recent.unshift(t.replace(/[<>&]/g, ""));
  recent.length = Math.min(recent.length, 3);
  midiStatus();
}

function emulatorMidi() {                // the emulator's own selector to all inputs (it asks for MIDI access itself)
  const sel = frame.contentDocument?.getElementById("midi");
  if (!sel) return false;
  sel.value = "*";
  sel.dispatchEvent(new Event("change"));
  return true;
}

midiBtn.addEventListener("click", async () => {
  midiSay.hidden = false;
  if (!navigator.requestMIDIAccess) { midiSay.textContent = "Este navegador no tiene Web MIDI: usa Chrome, Edge o Firefox."; return; }
  try {
    midi ||= await navigator.requestMIDIAccess();
  } catch {
    midiSay.textContent = "MIDI: el navegador no ha dado permiso.";
    return;
  }
  const hook = () => { for (const i of midi.inputs.values()) i.onmidimessage = heard; midiStatus(); };
  midi.onstatechange = hook;
  hook();
  if (!emulatorMidi()) midiSay.textContent = "MIDI: espera a que arranque el emulador y vuelve a pulsar.";
  else midiBtn.classList.add("on");
});

// (a restart keeps the choice: fm1-emu remembers it and reconnects when the machine starts)
show("loading");
frame.src = emulatorUrl();
