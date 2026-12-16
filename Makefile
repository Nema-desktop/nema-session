# Nema Session
PREFIX     ?= /usr/local
BINDIR     ?= $(PREFIX)/bin
DATADIR    ?= $(PREFIX)/share
MANDIR     ?= $(DATADIR)/man
LOCALEDIR  ?= $(DATADIR)/locale
SYSCONFDIR ?= /etc
DESTDIR    ?=

CC       ?= gcc
PKGS      = glib-2.0 gio-2.0 gio-unix-2.0
CFLAGS   ?= -O2
CFLAGS   += -std=gnu11 -Wall -Wextra -Iinclude -DLOCALEDIR='"$(LOCALEDIR)"' \
            $(shell pkg-config --cflags $(PKGS))
LDLIBS   += $(shell pkg-config --libs $(PKGS))

SRC      := $(wildcard src/*.c) $(wildcard src/backends/*.c)
OBJ      := $(patsubst %.c,build/%.o,$(SRC))
LIBOBJ   := $(filter-out build/src/main.o,$(OBJ))
LANGS    := $(patsubst po/%.po,%,$(wildcard po/*.po))
MOS      := $(foreach l,$(LANGS),build/locale/$(l)/LC_MESSAGES/nema-session.mo)
TESTS    := $(patsubst tests/%.c,build/tests/%,$(wildcard tests/test_*.c)) build/tests/mock-logind

all: nema-session $(if $(shell which msgfmt 2>/dev/null),$(MOS))

nema-session: $(OBJ)
	$(CC) $(LDFLAGS) $^ -o $@ $(LDLIBS)

build/%.o: %.c $(wildcard include/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/locale/%/LC_MESSAGES/nema-session.mo: po/%.po
	@mkdir -p $(dir $@)
	msgfmt -o $@ $<

build/tests/%: tests/%.c $(LIBOBJ)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Itests $< $(LIBOBJ) -o $@ $(LDLIBS)

check: nema-session $(TESTS)
	@for t in build/tests/test_*; do echo "== $$t"; $$t || exit 1; done
	sh tests/run-integration.sh ./nema-session

pot:
	xgettext --from-code=UTF-8 -k_ -kN_ -o po/nema-session.pot src/*.c src/backends/*.c

install: all
	install -Dm755 nema-session $(DESTDIR)$(BINDIR)/nema-session
	install -Dm644 data/nema-session.desktop $(DESTDIR)$(DATADIR)/xsessions/nema-session.desktop
	install -Dm644 data/nema-session-daemon.desktop $(DESTDIR)$(SYSCONFDIR)/xdg/autostart/nema-session-daemon.desktop
	sed 's|@BINDIR@|$(BINDIR)|' data/nema-session.service > build/nema-session.service
	install -Dm644 build/nema-session.service $(DESTDIR)$(PREFIX)/lib/systemd/user/nema-session.service
	install -Dm644 data/nema-session.conf $(DESTDIR)$(SYSCONFDIR)/nema-session/nema-session.conf
	install -Dm644 man/nema-session.1 $(DESTDIR)$(MANDIR)/man1/nema-session.1
	for l in $(LANGS); do \
	  if [ -f build/locale/$$l/LC_MESSAGES/nema-session.mo ]; then \
	    install -Dm644 build/locale/$$l/LC_MESSAGES/nema-session.mo \
	      $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/nema-session.mo; fi; done

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/nema-session
	rm -f $(DESTDIR)$(DATADIR)/xsessions/nema-session.desktop
	rm -f $(DESTDIR)$(SYSCONFDIR)/xdg/autostart/nema-session-daemon.desktop
	rm -f $(DESTDIR)$(PREFIX)/lib/systemd/user/nema-session.service
	rm -f $(DESTDIR)$(MANDIR)/man1/nema-session.1
	rm -f $(foreach l,$(LANGS),$(DESTDIR)$(LOCALEDIR)/$(l)/LC_MESSAGES/nema-session.mo)
	rm -rf $(DESTDIR)$(SYSCONFDIR)/nema-session   # only the shipped conf; user files in ~ are untouched

clean:
	rm -rf build nema-session

.PHONY: all check pot install uninstall clean
