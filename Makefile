PREFIX  = /usr/local
BINDIR  = $(PREFIX)/bin
SHARE   = $(PREFIX)/share/emc
CFLAGS  = -std=c89 -O2 -Wall -D_POSIX_C_SOURCE=200809L
ifeq ($(shell uname -s),OpenBSD)
CPPFLAGS += -I/usr/local/include
LDLIBS   = -L/usr/local/lib -ltcc -lpthread
else
LDLIBS   = -ltcc -ldl -lpthread
endif
VERSION = 0.1
# dir holding libtcc1.a; autodetected, override: make TCCLIB=/path
# OpenBSD's tcc package installs it under /usr/local/lib/tcc.
TCCLIB  = $(shell if [ "$$(uname -s)" = OpenBSD ] && [ -f /usr/local/lib/tcc/libtcc1.a ]; then echo /usr/local/lib/tcc; else d=$$(find /usr/lib /usr/lib64 /usr/local/lib -name libtcc1.a 2>/dev/null | head -n1); [ -n "$$d" ] && dirname "$$d"; fi)
TCCDEF  = $(if $(TCCLIB),-DTCC_LIBDIR='"$(TCCLIB)"')
BUILD   = build
SRCS    = $(wildcard src/*.c) $(wildcard src/api/*.c)
OBJS    = $(SRCS:%.c=$(BUILD)/%.o)
HDRS    = src/core.h src/json.h src/api.def scripts/emc.h

emc: $(OBJS)
	$(CC) -o $@ $(OBJS) $(LDLIBS)

$(BUILD)/%.o: %.c $(HDRS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc -DEMC_DIR='"$(SHARE)"' $(TCCDEF) -c -o $@ $<

install: emc
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(SHARE)
	install -m 755 emc $(DESTDIR)$(BINDIR)/emc
	install -m 644 scripts/*.c scripts/emc.h $(DESTDIR)$(SHARE)/

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/emc
	rm -rf $(DESTDIR)$(SHARE)

# every function in src/api/ must be in api.def (exported) and in emc.h (declared)
apicheck:
	@for f in src/api/ed_*.c; do n=$$(basename $$f .c); \
	  grep -q "^API($$n)$$" src/api.def || { echo "$$n: missing in src/api.def"; exit 1; }; \
	  grep -q "[ *]$$n(" scripts/emc.h || { echo "$$n: missing in scripts/emc.h"; exit 1; }; done
	@for n in $$(sed -n 's/^API(\(.*\))$$/\1/p' src/api.def); do \
	  grep -q "[ *]$$n(" scripts/emc.h || { echo "$$n: in api.def but not in scripts/emc.h"; exit 1; }; done

check: emc apicheck
	for f in scripts/*.c; do $(CC) -std=gnu99 -Wall -Wno-unused-function -fsyntax-only -Iscripts $$f || exit 1; done

# native tests: the core, UTF-8, wrap, JSON, the scripts, many daemon clients,
# child processes. under ASan/UBSan, no terminal needed.
#   make test            needs libtcc (like emc itself)
#   make test STUB=1     no libtcc: scripts cannot be JIT-compiled, everything else is tested
TESTSRCS = $(filter-out src/main.c,$(SRCS))
TESTCC   = $(CC) $(CPPFLAGS) -std=gnu99 -g -O0 -fsanitize=address,undefined -fno-sanitize-recover=undefined -Isrc
ifeq ($(STUB),1)
TESTCC  += -Itests/stub
TESTLIB  = tests/stub/tccstub.c -ldl -lpthread
else
TESTLIB  = $(LDLIBS)
endif
TESTSCRIPTS = movement edit kill info

test: $(HDRS)
	@mkdir -p $(BUILD)/tests
	$(TESTCC) -o $(BUILD)/tests/core_test tests/core_test.c $(TESTSRCS) $(TESTLIB)
	$(TESTCC) -o $(BUILD)/tests/daemon_test tests/daemon_test.c $(TESTSRCS) $(TESTLIB)
	$(TESTCC) -o $(BUILD)/tests/proc_test tests/proc_test.c $(TESTSRCS) $(TESTLIB)
	for n in $(TESTSCRIPTS); do $(CC) -std=gnu99 -g -Iscripts -Dinit=$${n}_init -c -o $(BUILD)/tests/$$n.o scripts/$$n.c || exit 1; done
	$(TESTCC) -o $(BUILD)/tests/script_test tests/script_test.c $(addprefix $(BUILD)/tests/,$(addsuffix .o,$(TESTSCRIPTS))) $(TESTSRCS) $(TESTLIB)
	$(BUILD)/tests/core_test && $(BUILD)/tests/script_test && $(BUILD)/tests/daemon_test && $(BUILD)/tests/proc_test

clean:
	rm -rf emc $(BUILD)

dist:
	cd .. && tar czf emc-$(VERSION).tar.gz emc-$(VERSION)

.PHONY: install uninstall check apicheck test clean dist
