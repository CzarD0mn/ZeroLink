# ZeroLink - build with: make        (needs libncurses-dev libcjson-dev libvterm-dev zlib1g-dev)
#            test with:  make check
#            install:    sudo make install [PREFIX=/usr/local]

VERSION  := 0.2.0
PREFIX   ?= /usr/local
# The CardputerZero launcher; its menu entry is installed only where it exists.
APPLAUNCH ?= $(wildcard /usr/share/APPLaunch)
DESTDIR  ?=
CC       ?= cc
PKG      ?= pkg-config
CFLAGS   ?= -O2 -g
CFLAGS   += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -DZL_VERSION='"$(VERSION)"' \
            $(shell $(PKG) --cflags ncursesw libcjson vterm)
LDLIBS   += $(shell $(PKG) --libs ncursesw libcjson vterm zlib)

BUILD    := build
CORE     := util paths config mailbox modems pat proc sysinfo installer demo fbdev kbd font fbterm devices radios rigctl
UI       := ui app screens_mail screens_radio screens_setup
CORE_OBJ := $(CORE:%=$(BUILD)/%.o)
UI_OBJ   := $(UI:%=$(BUILD)/%.o)

.PHONY: all check test lint clean install uninstall demo

all: $(BUILD)/zerolink

$(BUILD)/%.o: src/%.c $(wildcard src/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $@

$(BUILD)/zerolink: $(CORE_OBJ) $(UI_OBJ) $(BUILD)/main.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/test_zerolink: $(CORE_OBJ) $(BUILD)/tests.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/tests.o: tests/tests.c $(wildcard src/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -Isrc -c -o $@ $<

test: $(BUILD)/test_zerolink
	cd tests && ../$(BUILD)/test_zerolink

lint:
	@if command -v shellcheck >/dev/null; then \
	  (cd scripts && shellcheck -x *.sh lib/common.sh) && shellcheck install.sh && echo "shellcheck: ok"; \
	else echo "(shellcheck not installed, skipped)"; fi

check: all test lint

demo: $(BUILD)/zerolink
	$(BUILD)/zerolink --demo

install: $(BUILD)/zerolink
	install -D -s -m 755 $(BUILD)/zerolink $(DESTDIR)$(PREFIX)/bin/zerolink
	mkdir -p $(DESTDIR)$(PREFIX)/share/zerolink/scripts/lib
	install -m 755 scripts/*.sh $(DESTDIR)$(PREFIX)/share/zerolink/scripts/
	install -m 644 scripts/versions.env $(DESTDIR)$(PREFIX)/share/zerolink/scripts/
	install -m 644 scripts/lib/*.sh $(DESTDIR)$(PREFIX)/share/zerolink/scripts/lib/
	install -D -m 644 share/zerolink.desktop $(DESTDIR)$(PREFIX)/share/applications/zerolink.desktop
ifneq ($(APPLAUNCH),)
	mkdir -p $(DESTDIR)$(APPLAUNCH)/applications $(DESTDIR)$(APPLAUNCH)/share/images
	sed 's|@BINDIR@|$(PREFIX)/bin|' share/applaunch/zerolink.desktop.in > $(DESTDIR)$(APPLAUNCH)/applications/zerolink.desktop
	install -m 644 share/applaunch/zerolink.png share/applaunch/zerolink_100.png share/applaunch/zerolink_80.png \
		$(DESTDIR)$(APPLAUNCH)/share/images/
endif

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/zerolink $(DESTDIR)$(PREFIX)/share/applications/zerolink.desktop
	rm -rf $(DESTDIR)$(PREFIX)/share/zerolink
ifneq ($(APPLAUNCH),)
	rm -f $(DESTDIR)$(APPLAUNCH)/applications/zerolink.desktop $(DESTDIR)$(APPLAUNCH)/share/images/zerolink*.png
endif

clean:
	rm -rf $(BUILD)
