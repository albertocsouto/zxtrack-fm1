# Interface study: how the popular FM-1 firmwares do it, and what ZX TRACK takes from them

Read on 2026-11-28 from their manuals and READMEs:
- [SLOOP](https://github.com/isod89/sloop-fm1) (GUIDE.md)
- [KAWA](https://guizmoh.github.io/Kawa-Tracker-Fm1/manual/index.html) (a tracker)
- [MOONDAW](https://moondaw.com/manual.html) (a tracker)
- [FM-1 SID](https://github.com/joakimeriksson/fm1-sid) (GoatTracker editor, on fm1-dock)
- [Felucca](https://github.com/hugelton/Felucca/wiki/Controls)
- [X0X](https://github.com/charlesvestal/fm1-x0x/blob/main/docs/MANUAL.md)
- [Chipbox](https://ihavenocluewhatimdoing.com/chipbox/cheatsheet/)

## What they share

| Convention | Who | In ZX TRACK |
|---|---|---|
| The four knobs are labelled along the bottom of the screen, each in a fixed colour, and the labels change with the page | SLOOP, KAWA, X0X, Felucca (LARGE), Chipbox | **Yes.** K1–K4 in the Spectrum stripe's colours: red, yellow, green, cyan |
| A button opens its page; pressing it again goes to the next page of its group; HOME goes back home | KAWA, Felucca, SLOOP, X0X | **Yes:** HOME pattern, SEQ pattern ⇄ song, EDIT instrument, GLO options |
| SEQ = the sequence, EDIT = the sound, GLO = global/song settings | all, with variations | **Yes** |
| SELECT moves the rows/steps, ALGORITHM the track, PRESETS the pattern | KAWA, SLOOP (ALGORITHM = track on every screen), X0X, MOONDAW | **Yes:** SELECT row, ALGORITHM channel A/B/C, PRESETS song position |
| REC arms recording; red means recording; notes go in at the cursor and the cursor moves on by a step | KAWA, FM-1 SID, SLOOP, X0X | **Yes:** REC held + SELECT sets the step 0–16 (KAWA) |
| OCT− / OCT+ = octave; in a question OCT+ = yes, OCT− = no | Felucca, Chipbox (questions); all (octave) | **Yes** (the module takes the panel: `HB_F_PANEL`) |
| A modifier + OCT− / OCT+ = undo / redo | SLOOP (EDIT +), KAWA (SAVE +) | **Yes:** EDIT held + OCT− / OCT+ |
| ARP = clear / the tracker's shift key | KAWA (tap clears the cell; held + SELECT inserts/deletes rows) | **Yes** |
| Autosave when stopped; the SAVE light glows while changes are unsaved | SLOOP, X0X, Chipbox, KAWA (blinks) | **Yes:** about 3 s after the last change, only when stopped |
| PLAY from the cursor's place; a pattern-loop mode | MOONDAW, FM-1 SID, KAWA (LOOP / SONG); requested in SLOOP #259 | **Yes:** PLAY starts at the cursor's position; OPTIONS has SONG / LOOP |
| Mute the cursor's channel | FM-1 SID (LFO) | **Yes:** LFO |
| Help on a held button | X0X (any button), KAWA (HOME), Chipbox (GLO) | **Yes:** GLO held shows the page's card |
| Lit buttons are the ones that do something here; PLAY flashes on the beat | MOONDAW, Felucca, SLOOP | **Yes** |
| Header: page, instrument, octave, step, REC, PLAY, unsaved mark | FM-1 SID (`I01 O4 S1 * REC PLY`), X0X | **Yes** |

## Where they disagree, and what ZX TRACK picks

| Point | Choices seen | ZX TRACK |
|---|---|---|
| SAVE held | undo (Felucca), copy pattern (X0X), tools (KAWA) | **Send to the Spectrum by tape.** On the Spectrum, SAVE is the tape command |
| Note off | ARP (FM-1 SID), not a key (KAWA) | **ENV** (the envelope's release) |
| Song page | GLO (KAWA, Felucca), SEQ cycling (FM-1 SID), HOME cycling (X0X) | **SEQ** cycles pattern ⇄ song: the sequence stays on the sequence button |
| Insert/delete in the song | SCL/ENV (FM-1 SID), phrase menu (MOONDAW) | On SONG: **SCL** inserts, **ARP** deletes, **ENV** clones the pattern |

## ZX TRACK's map (the module takes the whole panel)

| | PATTERN (HOME) | SONG (SEQ) | INSTRUMENT (EDIT) | OPTIONS (GLO) |
|---|---|---|---|---|
| SELECT | row (REC held: step) | position | volume-table step | – |
| ALGORITHM | channel | – | noise period | – |
| PRESETS | song position | position | instrument number | – |
| K1 / K2 / K3 / K4 | NOTE / INS / VOL / PAT | PAT / LOOP / – / – | VOL / LEN / LOOP / NOISE | SPEED / ROWS / STEREO / MODE |
| keys | note (REC: written) | heard | heard: the instrument being edited | heard |
| ARP | tap clear; held + SELECT row insert/delete | delete position | AY ⇄ BEEPER (128: both chips) | NEW SONG (asks: OCT+ yes) |
| ENV | note off | clone pattern | noise on/off | – |
| SCL | – | insert position | tone on/off | – |
| LFO | mute the channel | – | – | – |

Everywhere:
- PLAY plays from the cursor's position; REC is record on/off.
- SAVE tap saves; SAVE held sends to tape.
- EDIT + OCT− / OCT+ undo / redo; OCT− / OCT+ alone change the octave.
- GLO held shows the help card.
- HOME goes back to PATTERN. HOME held 1.5 s opens fm1-dock's picker; that one is the host's.
