CC ?= cc
AR ?= ar
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic
PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
Y_INCLUDE_DIR ?= $(PREFIX)/yinclude
Y_RUNTIME_DIR ?= $(PREFIX)/ylib/runtime
Y_RUNTIME_INCLUDE_DIR ?= $(PREFIX)/include/y_

.PHONY: test-bare-function-call
 test-bare-function-call: ylang gyy
	sh tests/test_bare_function_call.sh

.PHONY: all clean libraries runtime FORCE test-block-syntax test-install test-diagnostics test-timeo test-lpdo test-file-io test-collections test-exceptions test-modules test-bytecode test-coroutines test-bytecode-format test-entryuse test-voidfunc test-auto-main test-oxy-stat install

LIBRARY_FILES := $(shell find . -type f -name '*.hly' -not -path './.git/*' -not -path './build/*' | LC_ALL=C sort)
EMBEDDER := build/embed_hly
EMBEDDED_SOURCE := build/embedded_libraries.c
RUNTIME_OBJECTS := build/y_runtime.o build/memory.o build/file_io.o build/embedded_libraries.o
RUNTIME_ARCHIVE := build/libyruntime.a

all: ylang gyy
libraries: $(EMBEDDED_SOURCE)
runtime: $(RUNTIME_ARCHIVE)
FORCE:

$(EMBEDDER): tools/embed_hly.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $<

$(EMBEDDED_SOURCE): FORCE $(EMBEDDER) src/embedded_libraries.h
	$(EMBEDDER) $@.tmp $(LIBRARY_FILES)
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

build/y_runtime.o: src/y_.c src/y_.h src/memory.h src/file_io.h src/embedded_libraries.h
	mkdir -p build
	$(CC) $(CFLAGS) -fPIC -Isrc -c src/y_.c -o $@

build/memory.o: src/memory.c src/memory.h
	mkdir -p build
	$(CC) $(CFLAGS) -fPIC -Isrc -c src/memory.c -o $@

build/file_io.o: src/file_io.c src/file_io.h
	mkdir -p build
	$(CC) $(CFLAGS) -fPIC -Isrc -c src/file_io.c -o $@

build/embedded_libraries.o: $(EMBEDDED_SOURCE) src/embedded_libraries.h
	mkdir -p build
	$(CC) $(CFLAGS) -fPIC -Isrc -c $(EMBEDDED_SOURCE) -o $@

$(RUNTIME_ARCHIVE): $(RUNTIME_OBJECTS)
	$(AR) rcs $@ $(RUNTIME_OBJECTS)

gyy: compiler/gyy.c src/y_.h $(RUNTIME_ARCHIVE)
	$(CC) $(CFLAGS) -Isrc -DGY_Y_PROJECT_ROOT='"$(CURDIR)"' -DGY_Y_RUNTIME_ARCHIVE='"$(CURDIR)/$(RUNTIME_ARCHIVE)"' -o $@ compiler/gyy.c $(RUNTIME_ARCHIVE) -lm

ylang: src/main.c src/y_.h $(RUNTIME_ARCHIVE)
	$(CC) $(CFLAGS) -Isrc -o $@ src/main.c $(RUNTIME_ARCHIVE) -lm

install: all
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(Y_INCLUDE_DIR) $(DESTDIR)$(Y_RUNTIME_DIR) $(DESTDIR)$(Y_RUNTIME_INCLUDE_DIR)
	install -m 755 ylang gyy $(DESTDIR)$(BINDIR)/
	install -m 644 $(RUNTIME_ARCHIVE) $(DESTDIR)$(Y_RUNTIME_DIR)/libyruntime.a
	install -m 644 src/y_.h $(DESTDIR)$(Y_RUNTIME_INCLUDE_DIR)/y_.h
	find yinclude -type f -name '*.hly' -exec install -m 644 {} $(DESTDIR)$(Y_INCLUDE_DIR)/ \;

clean:
	rm -f ylang y_ gyy $(EMBEDDER) $(EMBEDDED_SOURCE) $(RUNTIME_OBJECTS) $(RUNTIME_ARCHIVE)

test-diagnostics: gyy
	sh tests/test_multi_error.sh

test-timeo: ylang gyy
	sh tests/test_timeo.sh

test-lpdo: ylang gyy
	sh tests/test_lpdo.sh

test-file-io: ylang gyy
	sh tests/test_file_io.sh

test-collections: ylang gyy
	sh tests/test_collections.sh

test-exceptions: ylang gyy
	sh tests/test_exceptions.sh

test-modules: ylang gyy
	sh tests/test_modules.sh

test-bytecode: ylang gyy
	sh tests/test_bytecode.sh

test-coroutines: ylang gyy
	sh tests/test_coroutines.sh

test-bytecode-format: ylang
	sh tests/test_bytecode_format.sh

test-entryuse: ylang gyy
	sh tests/test_entryuse.sh

test-voidfunc: ylang gyy
	sh tests/test_voidfunc.sh

test-auto-main: ylang gyy
	sh tests/test_auto_main.sh

test-block-syntax: ylang gyy
	sh tests/test_block_syntax.sh

test-oxy-stat: ylang gyy
	sh tests/test_oxy_stat.sh

test-install: all
	@tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
		$(MAKE) install DESTDIR="$$tmp"; \
		test -x "$$tmp$(BINDIR)/ylang"; \
		test -x "$$tmp$(BINDIR)/gyy"; \
		test -f "$$tmp$(Y_INCLUDE_DIR)/ytdio.hly"; \
		test -f "$tmp$(Y_INCLUDE_DIR)/ytderr.hly"; \
		test -f "$tmp$(Y_INCLUDE_DIR)/oxy.hly"; \
		test -f "$$tmp$(Y_RUNTIME_DIR)/libyruntime.a"; \
		test -f "$$tmp$(Y_RUNTIME_INCLUDE_DIR)/y_.h"; \
		printf 'define external_probe() {\n writescrn >^ "external package works";\n};\n' > "$tmp$(Y_INCLUDE_DIR)/externalprobe.hly"; \
		printf '!#entryuse <ytdio.hly>;\n!#entryuse <externalprobe.hly>;\ndodef main() { external_probe(); };\n' > "$tmp/probe.ysrc"; \
		Y_INCLUDE_DIR="$tmp$(Y_INCLUDE_DIR)" Y_RUNTIME_ARCHIVE="$tmp$(Y_RUNTIME_DIR)/libyruntime.a" Y_RUNTIME_INCLUDE_DIR="$$tmp$(Y_RUNTIME_INCLUDE_DIR)" "$$tmp$(BINDIR)/gyy" "$$tmp/probe.ysrc" -o "$$tmp/probe"; \
		Y_INCLUDE_DIR="$tmp$(Y_INCLUDE_DIR)" "$tmp/probe" > "$tmp/probe.out"; \
		grep -qx 'external package works' "$$tmp/probe.out"; \
		echo 'PASS: system Y_ tools, entries, and runtime installation'
