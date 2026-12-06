PREFIX  = /usr/local
BINDIR  = $(PREFIX)/bin
SHARE   = $(PREFIX)/share/emc
CFLAGS  = -std=c89 -O2 -Wall
LDLIBS  = -ltcc -ldl -lpthread
VERSION = 0.1
# dir holding libtcc1.a; autodetected, override: make TCCLIB=/path
TCCLIB  = $(shell d=$$(find /usr/lib /usr/lib64 /usr/local/lib -name libtcc1.a 2>/dev/null | head -n1); [ -n "$$d" ] && dirname "$$d")
TCCDEF  = $(if $(TCCLIB),-DTCC_LIBDIR='"$(TCCLIB)"')
BUILD   = build
SRCS    = $(wildcard src/*.c) $(wildcard src/api/*.c)
OBJS    = $(SRCS:%.c=$(BUILD)/%.o)
HDRS    = src/core.h scripts/emc.h

emc: $(OBJS)
	$(CC) -o $@ $(OBJS) $(LDLIBS)

$(BUILD)/%.o: %.c $(HDRS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Isrc -DEMC_DIR='"$(SHARE)"' $(TCCDEF) -c -o $@ $<

install: emc
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(SHARE)
	install -m 755 emc $(DESTDIR)$(BINDIR)/emc
	install -m 644 scripts/*.c scripts/emc.h $(DESTDIR)$(SHARE)/

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/emc
	rm -rf $(DESTDIR)$(SHARE)

check: emc
	for f in scripts/*.c; do $(CC) -std=gnu99 -Wall -Wno-unused-function -fsyntax-only -Iscripts $$f || exit 1; done

clean:
	rm -rf emc $(BUILD)

dist:
	cd .. && tar czf emc-$(VERSION).tar.gz emc-$(VERSION)

.PHONY: install uninstall check clean dist
