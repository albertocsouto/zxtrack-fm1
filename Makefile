# ZX FM-1 tracker: host prototype (phase 1-2 of PLAN.md).
#   make          builds everything: player, demo song, WAV, .tap and tape audio
#   make test     the checks: assembler encodings, Z80 player vs reference model, tape round trip
#   make serve    the web page with the FM-1 emulated in the browser, at http://localhost:8642
#   make firmware ZX TRACK as a firmware of its own (fw/, on Dinghy): build/zxtrack.fwsc, checked by the preflight
PY      ?= python3 -I
CC      ?= cc
CFLAGS  ?= -O2 -std=c99 -Wall -Wextra
Z80_INC := -Ideps/Z80/API -Icore
B       := build
SONG    ?= demo
FRAMES   = $(shell $(PY) tools/zxsong.py info songs/$(SONG).zxs | sed -E 's/.* ([0-9]+) frames.*/\1/')

all: $(B)/zxtool $(B)/$(SONG).wav $(B)/$(SONG).tap $(B)/$(SONG)-tape.wav $(B)/fakedock \
     $(B)/$(SONG)-beep.wav $(B)/$(SONG)-beep.tap $(B)/$(SONG)-beep-tape.wav \
     $(B)/hybrid-hy.wav $(B)/hybrid-hy.tap $(B)/hybrid-hy-tape.wav

$(B):
	mkdir -p $(B)

player/tables.inc: tools/gen_tables.py
	$(PY) tools/gen_tables.py $@

player/beeper_tables.inc: tools/gen_tables.py
	$(PY) tools/gen_tables.py $@ beeper

$(B)/beeper.bin: player/beeper.asm player/beeper_tables.inc tools/z80asm.py | $(B)
	$(PY) tools/z80asm.py player/beeper.asm -o $@ --sym $(B)/beeper.sym

player/beeptab128.inc: tools/gen_tables.py
	$(PY) tools/gen_tables.py $@ beeptab128

$(B)/hybrid.bin: player/hybrid.asm player/tables.inc player/beeptab128.inc tools/z80asm.py | $(B)
	$(PY) tools/z80asm.py player/hybrid.asm -o $@ --sym $(B)/hybrid.sym

# a song for a 128 with both chips (instruments marked beeper on the speaker)
$(B)/%-hy.bin: songs/%.zxs $(B)/hybrid.bin tools/zxsong.py
	$(PY) tools/zxsong.py build $< --player $(B)/hybrid.bin --sym $(B)/hybrid.sym -o $@

$(B)/%-hy.wav: $(B)/%-hy.bin $(B)/zxtool
	$(B)/zxtool play $< --frames $$(( $(FRAMES) + 1 )) --wav $@ --trace-rows $(B)/$*-hy.rows

# the same song for a 48K's speaker
$(B)/%-beep.bin: songs/%.zxs $(B)/beeper.bin tools/zxsong.py
	$(PY) tools/zxsong.py build $< --player $(B)/beeper.bin --sym $(B)/beeper.sym -o $@

$(B)/%-beep.wav: $(B)/%-beep.bin $(B)/zxtool
	$(B)/zxtool play $< --frames $$(( $(FRAMES) + 1 )) --wav $@ --trace-rows $(B)/$*-beep.rows

$(B)/player.bin: player/player.asm player/tables.inc tools/z80asm.py | $(B)
	$(PY) tools/z80asm.py player/player.asm -o $@ --sym $(B)/player.sym

$(B)/Z80.o: core/z80_unit.c core/z80_zeta.h deps/Z80/sources/Z80.c | $(B)
	$(CC) -O2 -std=c99 $(Z80_INC) -c -o $@ $<

$(B)/zxtool: host/zxtool.c core/ay.c core/zxm.c core/tape.c core/song.c core/ay.h core/zxm.h core/tape.h core/song.h core/zxutil.h core/z80_zeta.h $(B)/Z80.o
	$(CC) $(CFLAGS) $(Z80_INC) -o $@ host/zxtool.c core/ay.c core/zxm.c core/tape.c core/song.c $(B)/Z80.o

$(B)/%.bin $(B)/%.expect: songs/%.zxs $(B)/player.bin tools/zxsong.py
	$(PY) tools/zxsong.py build $< --player $(B)/player.bin --sym $(B)/player.sym \
		-o $(B)/$*.bin --expect $(B)/$*.expect

$(B)/%.wav $(B)/%.regs: $(B)/%.bin $(B)/zxtool
	$(B)/zxtool play $< --frames $$(( $(FRAMES) + 1 )) --wav $(B)/$*.wav --regs $(B)/$*.regs

$(B)/%.tap: $(B)/%.bin $(B)/zxtool
	$(B)/zxtool tap $< -o $@ --name $*

$(B)/%-tape.wav: $(B)/%.tap $(B)/zxtool
	$(B)/zxtool tapewav $< -o $@

# The fm1-dock module (fm1/zxtrack), with the demo built in. On the computer it runs in fakedock;
# for the FM-1, fm1-dock's tools/hbmod.py builds the same sources with JieLi's toolchain.
DOCK_INC := -Ideps/fm1-dock/firmware/dock -Ifm1/zxtrack
fm1/zxtrack/song_image.h: $(B)/demo.bin tools/bin2c.py
	$(PY) tools/bin2c.py $< SONG_IMAGE $@

fm1/zxtrack/beeper_image.h: $(B)/beeper.bin tools/bin2c.py
	$(PY) tools/bin2c.py $< BEEPER_IMAGE $@

fm1/zxtrack/hybrid_image.h: $(B)/hybrid.bin tools/bin2c.py
	$(PY) tools/bin2c.py $< HYBRID_IMAGE $@

fm1-src: fm1/zxtrack/song_image.h fm1/zxtrack/beeper_image.h fm1/zxtrack/hybrid_image.h

$(B)/fakedock: host/fakedock.c fm1/zxtrack/zxtrack.c fm1/zxtrack/song_image.h fm1/zxtrack/beeper_image.h fm1/zxtrack/hybrid_image.h core/ay.c core/zxm.c core/tape.c core/song.c core/ay.h core/zxm.h core/tape.h core/song.h $(B)/Z80.o
	$(CC) $(CFLAGS) $(Z80_INC) $(DOCK_INC) '-DHB_DESC=const hb_module_t hb_module' -o $@ \
		host/fakedock.c fm1/zxtrack/zxtrack.c core/ay.c core/zxm.c core/tape.c core/song.c $(B)/Z80.o

$(B)/zxtrack-tape.wav: $(B)/demo.bin $(B)/zxtool
	$(B)/zxtool tap $< -o $(B)/zxtrack.tap --name zxtrack
	$(B)/zxtool tapewav $(B)/zxtrack.tap -o $@

# The module for the FM-1: JieLi's toolchain (deps/jieli, tools/get_toolchain.sh) run by fm1-dock's hbmod in
# Docker; and fm1-emu's headless fm1-live with fm1-dock 1.0.1 (deps/fm1-emu-bin, deps/fm1-dock-release).
JIELI_TC ?= $(shell cd deps/jieli/toolchain 2>/dev/null && pwd -P)
FM1_LIVE ?= $(CURDIR)/deps/fm1-emu-bin/fm1-emu-0.5.1-macos-arm64/fm1-live
DOCK_FWSC ?= $(CURDIR)/deps/fm1-dock-release/fm1-dock-1.0.1.fwsc
EMU_MS ?= 30000
EMU_KEYS ?=

fm1: fm1/zxtrack/song_image.h fm1/zxtrack/beeper_image.h fm1/zxtrack/hybrid_image.h | $(B)
	cd deps/fm1-dock && JIELI_TOOLCHAIN=$(JIELI_TC) HB_MOUNT=$(CURDIR) python3 tools/hbmod.py $(CURDIR)/fm1/zxtrack
	cp deps/fm1-dock/build/modules/zxtrack.dock $(B)/zxtrack.dock

emu: fm1
	FM1_LIVE=$(FM1_LIVE) python3 deps/fm1-dock/tools/dock.py emu --fwsc $(DOCK_FWSC) --deploy $(B)/zxtrack.dock \
		--ms $(EMU_MS) --keys "$(EMU_KEYS)" --out $(B)/emu
	@grep -i -E 'render|cycles|zxtrack|crash' $(B)/emu/log.txt || true

test: $(B)/hybrid-hy.wav $(B)/hybrid-hy.tap $(B)/hybrid-hy-tape.wav $(B)/demo-beep.wav $(B)/demo-beep.tap $(B)/demo-beep-tape.wav $(B)/$(SONG).regs $(B)/$(SONG).expect $(B)/$(SONG)-tape.wav $(B)/fakedock $(B)/demo.wav $(B)/zxtrack-tape.wav
	$(PY) tools/test_z80asm.py
	@if cmp -s $(B)/$(SONG).regs $(B)/$(SONG).expect; then \
		echo "player: the Z80 player's AY writes match the reference model ($$(wc -l < $(B)/$(SONG).regs | tr -d ' ') writes)"; \
	else \
		echo "player: MISMATCH, first differences:"; diff $(B)/$(SONG).regs $(B)/$(SONG).expect | head -20; exit 1; \
	fi
	$(B)/zxtool tapecheck $(B)/$(SONG).tap $(B)/$(SONG)-tape.wav
	tools/chunk_test.sh $(B) $$(( $(FRAMES) + 1 ))
	$(B)/zxtool recode $(B)/demo.bin
	$(B)/fakedock --seconds 15 --compare $(B)/demo.wav
	$(B)/fakedock --seconds 3 --send $(B)/demo.bin --compare $(B)/demo.wav
	$(B)/fakedock --seconds 31 --no-play --events 0:hold:9:800 --compare-mono $(B)/zxtrack-tape.wav --compare-from 800
	tools/editor_test.sh $(B)
	tools/beeper_test.sh $(B)
	$(B)/fakedock --seconds 15 --events 0:btn:7,0:enc:4:3,0:btn:12 --compare $(B)/demo-beep.wav
	$(B)/fakedock --seconds 15 --send $(B)/hybrid-hy.bin --compare $(B)/hybrid-hy.wav

# ZX TRACK as a firmware of its own: fw/ is a fork of Dinghy 0.6.1 (zvenson/dinghy) whose app is fw/firmware/src/
# zxtrack_fw.c, the host for fm1/zxtrack/zxtrack.c (the same source as the module). JieLi's toolchain in Docker (as for
# make fm1) and three files of the AC79 SDK (deps/ac79-sdk, checked against Dinghy's SHA-256). The package must pass
# the preflight: both flash chips in the program and the loader, the newer panel's table (tools/fm1_preflight.py).
AC79_SDK ?= $(CURDIR)/deps/ac79-sdk
FW_RELEASE ?=
firmware: fm1/zxtrack/song_image.h fm1/zxtrack/beeper_image.h fm1/zxtrack/hybrid_image.h | $(B)
	cd fw && JIELI_TOOLCHAIN=$(JIELI_TC) AC79_SDK=$(AC79_SDK) python3 -I tools/build.py $(if $(FW_RELEASE),--release $(FW_RELEASE))
	cp fw/build/zxtrack$(if $(FW_RELEASE),-$(FW_RELEASE)).fwsc $(B)/zxtrack.fwsc
	$(PY) tools/fm1_preflight.py package $(B)/zxtrack.fwsc --require-every-fm1

# the firmware in fm1-emu, headless: boots, PLAY at 3 s; build/fw-emu/panel.png and audio.wav
fw-emu: firmware
	FM1_LIVE=$(FM1_LIVE) python3 deps/fm1-dock/tools/dock.py emu --fwsc $(B)/zxtrack.fwsc --ms 8000 \
		--keys "3000:12,3100:12^" --out $(B)/fw-emu

# The web page with the FM-1 in the browser (fm1-emu) running fm1-dock with ZX TRACK, as a static site in build/site.
# It takes the module as make fm1 last built it (build/zxtrack.dock).
SITE ?= $(B)/site
PORT ?= 8642
site: $(B)/demo.wav $(B)/demo-beep.wav $(B)/hybrid-hy.wav $(B)/demo.tap $(B)/demo-beep.tap $(B)/hybrid-hy.tap
	tools/build_site.sh $(SITE)

serve: site
	@echo "http://localhost:$(PORT)"
	cd $(SITE) && python3 -m http.server $(PORT) --bind 127.0.0.1

# the site on GitHub Pages (origin's gh-pages branch)
pages: site
	tools/publish_pages.sh $(SITE)

clean:
	rm -rf $(B) player/tables.inc

.PHONY: all test clean fm1-src fm1 emu site serve firmware fw-emu pages
.SECONDARY:
