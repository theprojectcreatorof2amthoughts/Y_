CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic
PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
Y_INCLUDE_DIR ?= $(PREFIX)/yinclude

.PHONY: all clean libraries FORCE test-diagnostics test-timeo test-lpdo test-file-io test-collections test-exceptions test-modules test-bytecode test-coroutines test-bytecode-format test-entryuse install

LIBRARY_FILES := $(shell find . -type f -name '*.hly' -not -path './.git/*' -not -path './build/*' | LC_ALL=C sort)
EMBEDDER := build/embed_hly
EMBEDDED_SOURCE := build/embedded_libraries.c

all: ylang gyy
libraries: $(EMBEDDED_SOURCE)
FORCE:

$(EMBEDDER): tools/embed_hly.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $<

$(EMBEDDED_SOURCE): FORCE $(EMBEDDER) src/embedded_libraries.h
	$(EMBEDDER) $@.tmp $(LIBRARY_FILES)
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

gyy: compiler/gyy.c src/y_.c src/y_.h src/memory.c src/memory.h src/file_io.c src/file_io.h $(EMBEDDED_SOURCE)
	mkdir -p build
	$(CC) $(CFLAGS) -Isrc -DGY_Y_PROJECT_ROOT='"$(CURDIR)"' -DGY_Y_EMBEDDED_SOURCE='"$(CURDIR)/$(EMBEDDED_SOURCE)"' -o $@ compiler/gyy.c src/y_.c src/memory.c src/file_io.c $(EMBEDDED_SOURCE) -lm

ylang: src/main.c src/y_.c src/memory.c src/file_io.c src/y_.h src/memory.h src/file_io.h src/embedded_libraries.h $(EMBEDDED_SOURCE)
	$(CC) $(CFLAGS) -Isrc -o $@ src/main.c src/y_.c src/memory.c src/file_io.c $(EMBEDDED_SOURCE) -lm

install: all
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(Y_INCLUDE_DIR)
	install -m 755 ylang gyy $(DESTDIR)$(BINDIR)/
	find yinclude -type f -name '*.hly' -exec install -m 644 {} $(DESTDIR)$(Y_INCLUDE_DIR)/ \;

clean:
	rm -f ylang y_ gyy $(EMBEDDER) $(EMBEDDED_SOURCE)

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
