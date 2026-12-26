# Upstream build system of "greet": what a distribution packager receives.
# Honors the usual variables: PREFIX, SYSCONFDIR, DESTDIR, CFLAGS, LDFLAGS.
VERSION    ?= 1.0
PREFIX     ?= /usr
SYSCONFDIR ?= /etc
CFLAGS     ?= -O2 -Wall -Wextra

all: greet

greet: greet.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -DGREET_VERSION='"$(VERSION)"' \
		-DSYSCONFDIR='"$(SYSCONFDIR)"' $(LDFLAGS) -o $@ $<

# DESTDIR lets a packager install into a staging directory instead of /.
install: greet
	install -D -m 0755 greet $(DESTDIR)$(PREFIX)/bin/greet
	install -D -m 0644 greet.conf $(DESTDIR)$(SYSCONFDIR)/greet.conf

clean:
	rm -f greet

.PHONY: all install clean
