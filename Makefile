# ZeroLink - build with: make        (needs libncurses-dev libcjson-dev libvterm-dev zlib1g-dev)
#            test with:  make check
#            install:    sudo make install [PREFIX=/usr/local]
#            package:    make deb | make deb-rc [RC=n] | make deb-release   (see docs/PACKAGING.md)

VERSION  := 0.2.0
# Shown on the About screen. build-deb.sh passes its own; CHANNEL is test, rc
# or release there, and empty for a build by hand.
CHANNEL  ?=
COMMIT   ?= $(shell git describe --always --dirty --abbrev=7 --exclude='*' 2>/dev/null)
BUILT    ?= $(shell date -u '+%Y-%m-%d %H:%M UTC')
PREFIX   ?= /usr/local
# The CardputerZero launcher; its menu entry is installed only where it exists.
APPLAUNCH ?= $(wildcard /usr/share/APPLaunch)
# The freedesktop menu entry (usr/share/applications). The .deb leaves it out:
# the CardputerZero store only accepts files under the package's own names.
FREEDESKTOP ?= 1
DESTDIR  ?=
CC       ?= cc
PKG      ?= pkg-config
CFLAGS   ?= -O2 -g
EXTRA_CFLAGS ?=
CFLAGS   += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -DZL_VERSION='"$(VERSION)"' \
            $(shell $(PKG) --cflags ncursesw libcjson vterm) $(EXTRA_CFLAGS)
# libvterm is linked in statically (Debian's libvterm-dev ships libvterm.a),
# so the package doesn't need libvterm0 on the device: some CardputerZero
# images can't install it. VTERM_STATIC=0 links the shared library instead.
VTERM_STATIC ?= 1
ifeq ($(VTERM_STATIC),1)
LDLIBS   += $(shell $(PKG) --libs ncursesw libcjson zlib) -lm -Wl,-Bstatic $(shell $(PKG) --libs vterm) -Wl,-Bdynamic
else
LDLIBS   += $(shell $(PKG) --libs ncursesw libcjson vterm zlib) -lm
endif

BUILD    := build
CORE     := util paths config mailbox modems pat proc sysinfo installer demo fbdev kbd font fbterm devices radios rigctl report mixer desktop busy listen about
UI       := ui app screens_mail screens_radio screens_setup screens_audio
CORE_OBJ := $(CORE:%=$(BUILD)/%.o)
UI_OBJ   := $(UI:%=$(BUILD)/%.o)

.PHONY: all check test lint clean install uninstall demo deb deb-rc deb-release

all: $(BUILD)/zerolink

$(BUILD)/%.o: src/%.c $(wildcard src/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

# Only about.c knows the commit, so only it is rebuilt after a new one.
$(BUILD)/about.o: CFLAGS += -DZL_CHANNEL='"$(CHANNEL)"' -DZL_COMMIT='"$(COMMIT)"' -DZL_BUILT='"$(BUILT)"'
$(BUILD)/about.o: $(wildcard .git/logs/HEAD)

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
	  (cd scripts && shellcheck -x *.sh lib/common.sh) && shellcheck install.sh packaging/*.sh tools/*.sh \
	    && shellcheck -s sh packaging/debian/postinst && echo "shellcheck: ok"; \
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
	install -m 644 share/applaunch/icon-256.png $(DESTDIR)$(PREFIX)/share/zerolink/zerolink.png
ifneq ($(FREEDESKTOP),0)
	mkdir -p $(DESTDIR)$(PREFIX)/share/applications
	sed -e 's|^Exec=.*|Exec=$(PREFIX)/bin/zerolink|' -e 's|^Icon=.*|Icon=$(PREFIX)/share/zerolink/zerolink.png|' \
		share/zerolink.desktop > $(DESTDIR)$(PREFIX)/share/applications/zerolink.desktop
endif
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

# Debian packages, built only after every check passes (packaging/build-deb.sh).
deb:
	packaging/build-deb.sh test
deb-rc:
	packaging/build-deb.sh rc $(RC)
deb-release:
	packaging/build-deb.sh release
