# ZeroLink - build with: make        (needs libncurses-dev libcjson-dev)
#            test with:  make check
#            install:    sudo make install [PREFIX=/usr/local]

VERSION  := 0.2.0
PREFIX   ?= /usr/local
DESTDIR  ?=
CC       ?= cc
PKG      ?= pkg-config
CFLAGS   ?= -O2 -g
CFLAGS   += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -DZL_VERSION='"$(VERSION)"' \
            $(shell $(PKG) --cflags ncursesw libcjson)
LDLIBS   += $(shell $(PKG) --libs ncursesw libcjson)

BUILD    := build
CORE     := util paths config mailbox modems pat proc sysinfo installer demo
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

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/zerolink $(DESTDIR)$(PREFIX)/share/applications/zerolink.desktop
	rm -rf $(DESTDIR)$(PREFIX)/share/zerolink

clean:
	rm -rf $(BUILD)
