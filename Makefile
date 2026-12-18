# Nema Session
VERSION    := $(shell sed -n 's/^\#define NEMA_VERSION "\(.*\)"/\1/p' include/nema.h)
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
override CFLAGS += -std=gnu11 -Wall -Wextra -Iinclude -DLOCALEDIR='"$(LOCALEDIR)"' \
            $(shell pkg-config --cflags $(PKGS))
LDLIBS   += $(shell pkg-config --libs $(PKGS))

SRC      := $(wildcard src/*.c) $(wildcard src/backends/*.c)
OBJ      := $(patsubst %.c,build/%.o,$(SRC))
LIBOBJ   := $(filter-out build/src/main.o,$(OBJ))
LANGS    := $(patsubst po/%.po,%,$(wildcard po/*.po))
MOS      := $(foreach l,$(LANGS),build/locale/$(l)/LC_MESSAGES/nema-session.mo)
TESTS    := $(patsubst tests/%.c,build/tests/%,$(wildcard tests/test_*.c)) build/tests/mock-system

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

# The tests must not see the graphical session they are started from
# (makepkg and `make check` are often run inside a desktop).
CLEANENV = env -u DISPLAY -u WAYLAND_DISPLAY -u WAYLAND_SOCKET -u SWAYSOCK \
           -u HYPRLAND_INSTANCE_SIGNATURE -u I3SOCK -u XDG_SESSION_ID \
           -u XDG_SESSION_TYPE -u XDG_CURRENT_DESKTOP -u DESKTOP_SESSION \
           -u DBUS_SESSION_BUS_ADDRESS -u DBUS_SYSTEM_BUS_ADDRESS -u XDG_RUNTIME_DIR \
           -u XDG_SESSION_DESKTOP -u NEMA_DESKTOP -u NEMA_SESSION_BACKEND -u NEMA_WINDOW_HELPER

check: nema-session $(TESTS)
	@for t in build/tests/test_*; do echo "== $$t"; $(CLEANENV) $$t || exit 1; done
	$(CLEANENV) sh tests/run-integration.sh ./nema-session
	$(CLEANENV) sh tests/run-integration-2.sh ./nema-session

# regenerates po/nema-session.pot and checks po/ar.po (no xgettext needed)
pot:
	python3 po/gen.py

install: all
	install -Dm755 nema-session $(DESTDIR)$(BINDIR)/nema-session
	install -Dm644 data/nema-session.desktop $(DESTDIR)$(DATADIR)/xsessions/nema-session.desktop
	install -Dm644 data/nema-session-daemon.desktop $(DESTDIR)$(SYSCONFDIR)/xdg/autostart/nema-session-daemon.desktop
	sed 's|@BINDIR@|$(BINDIR)|' data/nema-session.service > build/nema-session.service
	install -Dm644 build/nema-session.service $(DESTDIR)$(PREFIX)/lib/systemd/user/nema-session.service
	install -Dm644 data/nema-session.conf $(DESTDIR)$(SYSCONFDIR)/nema-session/nema-session.conf
	install -Dm644 man/nema-session.1 $(DESTDIR)$(MANDIR)/man1/nema-session.1
	install -Dm644 data/completions/nema-session.bash $(DESTDIR)$(DATADIR)/bash-completion/completions/nema-session
	install -Dm644 data/completions/nema-session.zsh $(DESTDIR)$(DATADIR)/zsh/site-functions/_nema-session
	install -Dm644 data/completions/nema-session.fish $(DESTDIR)$(DATADIR)/fish/vendor_completions.d/nema-session.fish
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
	rm -f $(DESTDIR)$(DATADIR)/bash-completion/completions/nema-session
	rm -f $(DESTDIR)$(DATADIR)/zsh/site-functions/_nema-session
	rm -f $(DESTDIR)$(DATADIR)/fish/vendor_completions.d/nema-session.fish
	rm -f $(foreach l,$(LANGS),$(DESTDIR)$(LOCALEDIR)/$(l)/LC_MESSAGES/nema-session.mo)
	rm -rf $(DESTDIR)$(SYSCONFDIR)/nema-session   # only the shipped conf; user files in ~ are untouched

# source tarball: nema-session-VERSION.tar.gz (no build products)
dist: clean
	@d=nema-session-$(VERSION); rm -rf build/dist; mkdir -p build/dist/$$d; \
	tar cf - --exclude=./build --exclude=./.git --exclude=./nema-session . | tar xf - -C build/dist/$$d; \
	tar czf $$d.tar.gz -C build/dist $$d; rm -rf build/dist; echo "created $$d.tar.gz"

clean:
	rm -rf build nema-session

.PHONY: all check pot install uninstall clean dist
