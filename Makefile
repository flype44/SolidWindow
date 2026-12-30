# SolidWindow build, from WSL (Debian).   make        build/SolidWindow
#
# m68k-amigaos-gcc 6.5.0b 250215183648 (bebbo)
AMIGA_CC ?= $(HOME)/amiga-gcc/bin/m68k-amigaos-gcc

# -fno-peephole2: that build's m68k peephole2 merges two clears of adjacent fields into one clr.l
# whatever their sizes (amigaos_gcc skill, TIPS.md 2026-11-21); keep it on every build of the author's.
CFLAGS = -noixemul -O2 -fno-peephole2 -m68020 -std=gnu99 -Wall -Wextra -Wno-pointer-sign \
         -DBUILD_DATE='"$(shell date +%d.%m.%Y)"'

all: build/SolidWindow

build:
	mkdir -p build

SRC = src/SolidWindow.c src/Config.c src/Gui.c
HDR = src/SolidWindow.h

build/SolidWindow: $(SRC) $(HDR) | build
	$(AMIGA_CC) $(CFLAGS) -g -o build/SolidWindow.sym $(SRC)
	$(HOME)/amiga-gcc/bin/m68k-amigaos-strip -o $@ build/SolidWindow.sym

# Telemetry build: the same code plus the counters of "SolidWindow.telemetry".
# It reads the time with brcm-timer.device when present (headers of its SDK), else timer.device.
BRCM_SDK ?= /mnt/c/Developers/VideoCoreProject/brcm-timer.device/build/install/sdk
stats: build/SolidWindow-stats

build/SolidWindow-stats: $(SRC) $(HDR) | build
	$(AMIGA_CC) $(CFLAGS) -I$(BRCM_SDK)/include -DSW_STATS -g -o build/SolidWindow-stats.sym $(SRC)
	$(HOME)/amiga-gcc/bin/m68k-amigaos-strip -o $@ build/SolidWindow-stats.sym

# The two places a commodity lives on an Amiga: SYS:Tools/Commodities (installed), and a copy in
# SYS:WBStartup (started with the system). Both get the program and its icon; each copy keeps its
# own tooltypes, so the "Save" of the window changes the icon of the copy that runs.
# release/ mirrors them; icons/SolidWindow.info is the master icon (made with C:UpdateIcon).
release: build/SolidWindow icons/SolidWindow.info
	rm -rf release
	mkdir -p release/Tools/Commodities release/WBStartup
	for d in release/Tools/Commodities release/WBStartup; do \
	    cp build/SolidWindow $$d/SolidWindow; cp icons/SolidWindow.info $$d/SolidWindow.info; done

clean:
	rm -rf build release

.PHONY: all stats release clean
