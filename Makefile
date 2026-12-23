# FEZ build. Plain make and a C compiler; SDL2 for the apps.
#   make test      build and run the tests
#   make check     the tests, every example patch rendered, and both again under the undefined-behaviour checker
#   make           build the SDL app (build/fez)
#   make lib       build FEZ as a library (build/libfez.a) for another program to use
# Every program, object and library goes in build/ (B), so the repo's top folder holds only source. `make render` and the
# other tool names still work: each is a short name for its file in build/.
CC      ?= cc
B       := build
# -D_DEFAULT_SOURCE: strict C99 hides POSIX calls (opendir, mkdir) on Linux's glibc; macOS shows them anyway.
# -ffp-contract=off: never fuse a*b+c into one instruction. A fused multiply-add rounds differently, and compilers on
# Apple Silicon and ARM fuse by default; this keeps the Lorenz attractor and the filters giving the same numbers on every machine.
CFLAGS  ?= -std=c99 -D_DEFAULT_SOURCE -O2 -g -Wall -Wextra -Wpedantic -ffp-contract=off
# The version: one line in the file VERSION, bumped for each release. It names the release files (make mac-dmg and the rest)
# and is built into the program, which shows it in the handheld menu and the desktop help page (FEZ_VERSION).
VERSION ?= $(shell cat VERSION)
CFLAGS  += -DFEZ_VERSION='"$(VERSION)"'
CORE    := $(wildcard core/*.c)
SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null)
SDL_LIBS   := $(shell sdl2-config --libs 2>/dev/null)

all: $(B)/fez

# The app: a tiled desktop window, or with --brick the handheld version (256x192, Brick-style buttons) of the same screens.
# PLATFORM is the part that talks to the operating system (SDL, MIDI, the OSC socket); the tests and picture tools build the rest without it.
DESK := $(wildcard desk/*.c)
PLATFORM := desk/main.c desk/host_devices.c desk/host_audio.c desk/midi.c desk/osc.c
UI := $(filter-out $(PLATFORM),$(DESK))
# MIDI on macOS is CoreMIDI, a system framework (Linux reads device files; Windows' winmm is linked in the win build)
OS_LIBS := $(if $(filter Darwin,$(shell uname -s)),-framework CoreMIDI -framework CoreFoundation,)

$(B)/fez: $(CORE) $(DESK) core/*.h desk/*.h VERSION
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(SDL_CFLAGS) $(CORE) $(DESK) -o $@ $(SDL_LIBS) $(OS_LIBS) -lm

TESTS := $(wildcard test/*.c)

$(B)/render: $(CORE) tools/render.c core/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore $(CORE) tools/render.c -o $@ -lm

# Plays the code in the manual's chapters into WAV files (see tools/clips.c). tools/clips.sh runs it.
$(B)/clips: $(CORE) tools/clips.c core/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore $(CORE) tools/clips.c -o $@ -lm

# Runs a patch with no sound card and writes the synth's state as a Lua table (see tools/dump.c): build/dump PATCH [SECONDS [OUT.lua [SNAPSHOTS]]]
$(B)/dump: $(CORE) tools/dump.c core/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore $(CORE) tools/dump.c -o $@ -lm

# the tests also build the UI code (everything in desk/ except the SDL shell), to test the handheld controls
$(B)/test_core: $(CORE) $(DESK) $(TESTS) core/*.h desk/*.h test/test.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk -Itest $(CORE) $(UI) $(TESTS) -o $@ -lm

test: $(B)/test_core
	$(B)/test_core

# The checks to run before a commit. 1) the tests; 2) every example patch rendered (silence, NaN and runaway feedback show
# as SILENT, NAN or a peak at 1.000) and one at full feedback; 3) the tests and the renders again built with
# -fsanitize=undefined,float-cast-overflow, which stops at the first overflow, bad shift or out-of-range index. (UBSan, not ASan: ASan hangs on
# macOS here.) The checked builds are build/ubsan_*, kept apart so they never replace the normal ones.
UBSAN := -fsanitize=undefined,float-cast-overflow -fno-sanitize-recover=all

$(B)/ubsan_test: $(CORE) $(DESK) $(TESTS) core/*.h desk/*.h test/test.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(UBSAN) -Icore -Idesk -Itest $(CORE) $(UI) $(TESTS) -o $@ -lm

$(B)/ubsan_render: $(CORE) tools/render.c core/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(UBSAN) -Icore $(CORE) tools/render.c -o $@ -lm

check: test $(B)/render $(B)/ubsan_test $(B)/ubsan_render
	$(B)/render all
	$(B)/render 12 20 $(B)/stress.wav stress | tail -1
	$(B)/ubsan_test
	$(B)/ubsan_render all > /dev/null
	$(B)/ubsan_render 12 20 $(B)/stress.wav stress > /dev/null
	@rm -f $(B)/stress.wav
	@# the developer's guide names every source file, so its file-by-file section cannot fall behind unnoticed
	@for f in core/*.[ch] desk/*.[ch] tools/*.c test/*.[ch]; do grep -qF "$$(basename $$f)" docs/DEVELOPING.md || { echo "docs/DEVELOPING.md does not mention $$f"; exit 1; }; done
	@echo "check ok"

# Short names: make fez, make render and so on build the file in build/.
fez render clips dump test_core padshot tabshot deskshot uishot drawbench demo fez_mac: %: $(B)/%

# Install the desktop app (Linux and macOS): make install, or make install PREFIX=~/.local. DESTDIR is for packagers.
# The program, and on Linux its menu entries (linux/fez.desktop, and fez-tablet.desktop for `--tablet --fullscreen`) and icon, so launchers and docks show FEZ with its icon;
# after a PREFIX=~/.local install the menu may need a log out and in. Patches and recordings live in ~/FEZ, made on first run.
PREFIX ?= /usr/local
LINUX := $(filter Linux,$(shell uname -s))

install: $(B)/fez
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 $(B)/fez $(DESTDIR)$(PREFIX)/bin/fez
ifneq ($(LINUX),)
	install -d $(DESTDIR)$(PREFIX)/share/applications $(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps
	install -m 644 linux/fez.desktop linux/fez-tablet.desktop $(DESTDIR)$(PREFIX)/share/applications/
	install -m 644 mac/icon.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/fez.png
endif

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/fez
ifneq ($(LINUX),)
	rm -f $(DESTDIR)$(PREFIX)/share/applications/fez.desktop $(DESTDIR)$(PREFIX)/share/applications/fez-tablet.desktop $(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/fez.png
endif

# ---- FEZ as a library, for another program that wants the synth and the screens without FEZ's own window (a VR front
# end, a plugin). libfez.a holds the core and the screens: everything the tests build, so no SDL, MIDI or OSC. The program
# gives it its own sound, input and window. make install-lib puts the library, every header (in include/fez/) and fez.pc
# under PREFIX, so the program builds with  cc $(pkg-config --cflags fez) ... $(pkg-config --libs fez).
# Each file is compiled to build/obj/core/x.o or build/obj/desk/x.o, then the objects are gathered into one archive.
LIB_OBJ := $(patsubst %.c,$(B)/obj/%.o,$(CORE) $(UI))

$(B)/obj/%.o: %.c core/*.h desk/*.h VERSION
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Icore -Idesk -c $< -o $@

$(B)/libfez.a: $(LIB_OBJ)
	rm -f $@
	$(AR) rcs $@ $(LIB_OBJ)

lib: $(B)/libfez.a

# fez.pc tells pkg-config where the headers and the library went: one line each for the compile and the link.
install-lib: $(B)/libfez.a
	install -d $(DESTDIR)$(PREFIX)/lib/pkgconfig $(DESTDIR)$(PREFIX)/include/fez
	install -m 644 $(B)/libfez.a $(DESTDIR)$(PREFIX)/lib/libfez.a
	install -m 644 core/*.h desk/*.h $(DESTDIR)$(PREFIX)/include/fez
	printf 'prefix=%s\nName: fez\nDescription: FEZ, the Forth-programmable synth: core and screens\nVersion: %s\nCflags: -I$${prefix}/include/fez\nLibs: -L$${prefix}/lib -lfez -lm\n' \
	  '$(PREFIX)' '$(VERSION)' > $(DESTDIR)$(PREFIX)/lib/pkgconfig/fez.pc

uninstall-lib:
	rm -rf $(DESTDIR)$(PREFIX)/lib/libfez.a $(DESTDIR)$(PREFIX)/lib/pkgconfig/fez.pc $(DESTDIR)$(PREFIX)/include/fez

clean:
	rm -rf $(B) dist *.ppm

# Cross-build for the TrimUI Brick: run inside the toolchain container (brick/build.sh does that). The container's environment
# supplies CC (an aarch64 compiler) and pkg-config pointing at the Brick's own SDL2. Output goes to dist/, so it never overwrites
# the ./fez you run on this machine.
brick: dist/fez dist/probe dist/drawbench

dist/drawbench: $(CORE) $(DESK) tools/drawbench.c core/*.h desk/*.h
	mkdir -p dist
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) $(UI) tools/drawbench.c -o $@ -lm

dist/fez: $(CORE) $(DESK) core/*.h desk/*.h VERSION
	mkdir -p dist
	$(CC) $(CFLAGS) -Icore -Idesk $(shell pkg-config --cflags sdl2) $(CORE) $(DESK) -o $@ $(shell pkg-config --libs sdl2) -lm

dist/probe: brick/probe.c
	mkdir -p dist
	$(CC) -std=c99 -O2 -Wall $(shell pkg-config --cflags sdl2) brick/probe.c -o $@ $(shell pkg-config --libs sdl2) -lm

# The manual: one HTML page built from docs/ and the tables in core/ and the colours in desk/palette.c (see tools/manual.c). Output: docs/manual.html.
manual: docs/manual.html docs/quickstart.html docs/cheatsheet.html

$(B)/manual_gen: $(CORE) desk/palette.c tools/manual.c core/*.h desk/palette.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) desk/palette.c tools/manual.c -o $(B)/manual_gen -lm

docs/manual.html: $(B)/manual_gen docs/template.html docs/style.css $(wildcard docs/chapters/*.html) $(wildcard docs/shots/*.png) $(wildcard docs/audio/*.mp3)
	$(B)/manual_gen docs/manual.html

docs/cheatsheet.html: $(B)/manual_gen docs/style.css docs/quickstart_template.html docs/cheatsheet_body.html
	$(B)/manual_gen $@ docs/quickstart_template.html "Cheat sheet" docs/cheatsheet_body.html

docs/quickstart.html: $(B)/manual_gen docs/style.css docs/quickstart_template.html docs/quickstart_body.html
	$(B)/manual_gen $@ docs/quickstart_template.html "Quick start" docs/quickstart_body.html

# The zips of the Brick build for a GitHub release, one per launcher: run brick/build.sh first (it needs Docker), then   make brick-zip
# The NextUI one (also MinUI) holds one folder, FEZ.pak, which the user copies to Tools/tg5040/ on the card. (It was called
# FEZ-brick until 0.5.5; named for the launcher, like the other two, since the Brick runs all three.)
brick-zip:
	@test -d dist/FEZ.pak || { echo "dist/FEZ.pak is missing: run brick/build.sh first"; exit 1; }
	rm -f dist/FEZ-nextui-v$(VERSION).zip
	cd dist && zip -qr FEZ-nextui-v$(VERSION).zip FEZ.pak
	@echo "made dist/FEZ-nextui-v$(VERSION).zip"
	rm -f dist/FEZ-knulli-v$(VERSION).zip
	cd dist/knulli && zip -qr ../FEZ-knulli-v$(VERSION).zip ports    # unzip at /userdata/roms: it fills ports/
	@echo "made dist/FEZ-knulli-v$(VERSION).zip"
	rm -f dist/FEZ-trimui-v$(VERSION).zip
	cd dist/trimui && zip -qr ../FEZ-trimui-v$(VERSION).zip Apps     # unzip at the card's root: it fills Apps/
	@echo "made dist/FEZ-trimui-v$(VERSION).zip"

# ---- macOS app: make mac-app, mac-zip or mac-dmg  (VERSION=0.1.0 names the release; see mac/Info.plist and mac/make_icon.py)
# SDL2 is linked into the program, so it runs on a Mac without Homebrew. It is signed ad hoc ("-"), which is enough to run
# on the Mac that made it; on another Mac the user right-clicks the app and chooses Open once (README says so).
# For a double-click install a Developer ID signature and notarisation are needed (US$99 a year); that is not set up.
APP := dist/FEZ.app

# SDL2 linked in as a library file (libSDL2.a, which Homebrew provides), so the program needs no SDL2 installed. macOS itself
# can never be linked fully statically (libSystem and the system frameworks are always shared), but those are on every Mac.
$(B)/fez_mac: $(CORE) $(DESK) core/*.h desk/*.h VERSION
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(SDL_CFLAGS) $(CORE) $(DESK) -o $@ $(shell sdl2-config --static-libs) $(OS_LIBS) -lm

mac/FEZ.icns: mac/make_icon.py
	python3 mac/make_icon.py

mac-app: $(B)/fez_mac mac/FEZ.icns mac/Info.plist
	rm -rf $(APP)
	mkdir -p $(APP)/Contents/MacOS $(APP)/Contents/Resources
	cp $(B)/fez_mac $(APP)/Contents/MacOS/fez
	cp mac/FEZ.icns $(APP)/Contents/Resources/FEZ.icns
	sed 's/@VERSION@/$(VERSION)/g' mac/Info.plist > $(APP)/Contents/Info.plist
	codesign --force --deep --sign - $(APP)
	@echo "made $(APP)"

# ditto, not zip: plain zip can break the signature
mac-zip: mac-app
	rm -f dist/FEZ-mac-v$(VERSION).zip
	ditto -c -k --keepParent $(APP) dist/FEZ-mac-v$(VERSION).zip
	@echo "made dist/FEZ-mac-v$(VERSION).zip"

mac-dmg: mac-app
	rm -rf dist/dmg dist/FEZ-mac-v$(VERSION).dmg
	mkdir dist/dmg
	cp -R $(APP) dist/dmg/
	ln -s /Applications dist/dmg/Applications
	hdiutil create -quiet -volname "FEZ $(VERSION)" -srcfolder dist/dmg -ov dist/FEZ-mac-v$(VERSION).dmg
	rm -rf dist/dmg
	@echo "made dist/FEZ-mac-v$(VERSION).dmg"

# ---- Windows: cross-built on the Mac with MinGW. One fez.exe with SDL2 linked in (Windows' own libraries are always there).
#   brew install mingw-w64      once
#   make win-sdl                once: downloads SDL2's MinGW package into ~/sdk (not into the repo)
#   make win-zip VERSION=0.1.0  dist/FEZ-win-v0.1.0.zip
WIN_SDL_VERSION := 2.32.10
WIN_SDL ?= $(HOME)/sdk/SDL2-$(WIN_SDL_VERSION)/x86_64-w64-mingw32
WIN_CC  ?= x86_64-w64-mingw32-gcc

win-sdl:
	mkdir -p $(HOME)/sdk
	curl -sL -o $(HOME)/sdk/sdl-mingw.tgz https://github.com/libsdl-org/SDL/releases/download/release-$(WIN_SDL_VERSION)/SDL2-devel-$(WIN_SDL_VERSION)-mingw.tar.gz
	tar xzf $(HOME)/sdk/sdl-mingw.tgz -C $(HOME)/sdk
	rm $(HOME)/sdk/sdl-mingw.tgz

# -mwindows: no console window. SDL2main supplies WinMain. The libraries are what `sdl2-config --static-libs` lists for MinGW.
dist/FEZ.exe: $(CORE) $(DESK) core/*.h desk/*.h VERSION mac/fez.rc mac/FEZ.ico
	@test -d $(WIN_SDL) || { echo "SDL2 for MinGW not found in $(WIN_SDL): run make win-sdl"; exit 1; }
	mkdir -p dist
	x86_64-w64-mingw32-windres -I mac mac/fez.rc -O coff -o dist/fez_icon.o
	$(WIN_CC) $(CFLAGS) -Icore -Idesk -I$(WIN_SDL)/include/SDL2 $(CORE) $(DESK) dist/fez_icon.o -o $@ \
	  -s -L$(WIN_SDL)/lib -lmingw32 -lSDL2main -lSDL2 -mwindows -static -lm -ldinput8 -ldxguid -luser32 -lgdi32 -lwinmm -limm32 \
	  -lole32 -loleaut32 -lshell32 -lsetupapi -lversion -luuid -lcfgmgr32
	rm -f dist/fez_icon.o

win-zip: dist/FEZ.exe
	rm -f dist/FEZ-win-v$(VERSION).zip
	cd dist && zip -q FEZ-win-v$(VERSION).zip FEZ.exe
	@echo "made dist/FEZ-win-v$(VERSION).zip"

.PHONY: all test check fez render clips dump test_core padshot tabshot deskshot uishot drawbench demo fez_mac install uninstall lib install-lib uninstall-lib clean brick manual brick-zip mac-app mac-zip mac-dmg win-sdl win-zip

# Draws every handheld screen to a picture file without a window (see tools/padshot.c).
$(B)/padshot: $(CORE) $(DESK) tools/padshot.c core/*.h desk/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) $(UI) tools/padshot.c -o $@ -lm

# Draws the tablet UI (fez --tablet) to picture files without a window (see tools/tabshot.c).
$(B)/tabshot: $(CORE) $(DESK) tools/tabshot.c core/*.h desk/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) $(UI) tools/tabshot.c -o $@ -lm

# The 30 second portrait demo video: build/demo OUT_DIR   (needs ffmpeg; see tools/demo.c)
$(B)/demo: $(CORE) $(DESK) tools/demo.c core/*.h desk/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) $(UI) tools/demo.c -o $@ -lm

# Draws the UI toolkit's test page to picture files, at every scale and in every theme (see tools/uishot.c).
$(B)/uishot: $(CORE) $(DESK) tools/uishot.c core/*.h desk/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) $(UI) tools/uishot.c -o $@ -lm

# Times the drawing of every screen, without a window (see tools/drawbench.c).
$(B)/drawbench: $(CORE) $(DESK) tools/drawbench.c core/*.h desk/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) $(UI) tools/drawbench.c -o $@ -lm

# Draws the desktop layouts to picture files without a window (see tools/deskshot.c).
$(B)/deskshot: $(CORE) $(DESK) tools/deskshot.c core/*.h desk/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Icore -Idesk $(CORE) $(UI) tools/deskshot.c -o $@ -lm
