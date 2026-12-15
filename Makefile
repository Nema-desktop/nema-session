CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
PKGS    := libsystemd
CFLAGS  += $(shell pkg-config --cflags $(PKGS))
LDLIBS  += $(shell pkg-config --libs $(PKGS))
PREFIX  ?= /usr/local

all: nema-session

nema-session: nema-session.c
	$(CC) $(CFLAGS) $< -o $@ $(LDLIBS)

install: nema-session
	install -Dm755 nema-session $(DESTDIR)$(PREFIX)/bin/nema-session

clean:
	rm -f nema-session

.PHONY: all install clean
