# gyy: Y_ native compiler

`gyy` accepts one Y_ entry file plus any number of Y_ modules. Source files may use
`.ysrc`, `.hly`, or `.yaq`. It compiles the whole set into one native executable.

```sh
make
gyy --check main.ysrc math.ysrc strings.hly tools.yaq
gyy main.ysrc math.ysrc strings.hly tools.yaq --optimize=2 --warn-all -o app
./app

make test-diagnostics
```

The first `.ysrc` file on the command line is the entry program. Any additional `.ysrc` files, along with `.hly` and `.yaq` files, are loaded as
modules into the same global environment **before** the entry program runs. This
allows the entry file to call procedures defined in any linked module. Module
files are embedded in the executable; they do not need to be present when the
executable starts. Existing `!#libinc` and `!#adeq` directives still load their
explicitly named external files at runtime. `!#inclib` continues to use the HLY
libraries embedded when the Y_ project is built.

`gyy` also accepts one textual LLVM IR `.ll` file by itself due to keeping this in the newest version of `gyy`, because it used LLVM when experimental.

## Building a loadable Y_ module

Use `--module` to build a platform-native `.ysrm` shared library instead of a standalone executable:

~~~sh
gyy --module library.ysrc helpers.ysrc -o library.ysrm
~~~

The first `.ysrc` file is the module entry. Additional `.ysrc`, `.hly`, and `.yaq` files are bundled and initialized in the same Y_ environment, just like ordinary multi-file `gyy` builds. The module exports the versioned C ABI symbols `y_module_abi_version`, `y_module_name`, and `y_module_run`. Y++ loads it with `ylang++ --y-module library.ysrm program.ysrpp`. A `.ysrm` is native to its build platform and architecture.

This initial module ABI executes a Y_ module in its own Y_ runtime environment. It does not yet expose Y_ variables or procedures as Y++ values; cross-language function/value exports are a later ABI layer.

## Diagnostics and warning options

`gyy --check file.ysrc` parses source without executing it or invoking Clang. When it encounters independent syntax errors, it attempts to recover at the next Y_ statement and reports multiple diagnostics with file, line, and column locations, source-line snippets, and carets. Diagnostic locations and carets are colored when stderr is a terminal; set `NO_COLOR` to disable color. For example, diagnostics begin with `source.ysrc:12:8: error: ...`. The compiler also performs a static name-analysis pass before invoking Clang: references to undefined variables and calls to undefined functions are rejected at compile time, including references inside procedure bodies. This pass does not execute the source program. The check mode accepts linked `.ysrc`, `.hly`, and `.yaq` files and requires at least one `.ysrc` entry file, although `gyy` automatically checks the files when compiling without `--check`.

Clang's native warnings are shown with source locations and warning option names. Supported Clang options include `-Wall`, `-Wextra`, `-Wpedantic`, `-Werror`, `-Wno-WARNING`, and `-Werror=WARNING`, plus `-g` and `-O0` through `-O3`. `--clang PATH` or the `LLVM_CLANG` environment variable selects Clang. Y_ also provides compiler-native aliases: `--warn-all` enables `-Wall`, `--warn-extra` enables `-Wextra`, `--optimize=0` through `--optimize=3` select optimization levels, and `--debug-info` includes debug symbols. These are `gyy` options, separate from `gy++`'s `--xx-*` options.

The current backend packages Y_ source and the existing interpreter/runtime into
a native executable. It is a native executable build with module bundling, not
yet a direct Y_-to-LLVM-IR frontend.

## Installed runtime

The interpreter/compiler support code is built as the static archive `build/libyruntime.a`. `ylang` and `gyy` link against this archive, and native programs produced by `gyy` link it as well. `make install` places the archive at `/usr/ylib/runtime/libyruntime.a` and the public runtime header at `/usr/include/y_/y_.h`. An installed `gyy` first checks its build-time archive path, then the system path. Set `Y_RUNTIME_ARCHIVE` or `Y_RUNTIME_INCLUDE_DIR` to override those paths.
