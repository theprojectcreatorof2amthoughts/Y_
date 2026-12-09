# Y_ Language Guide

Y_ is an interpreted language with its own vocabulary. Source files use `.ysrc`. Ordinary statements end with semicolons; function declarations and brace-delimited control-flow blocks end with `}` and do not take a trailing semicolon. Entry directives such as `!#entryuse` are written without a trailing semicolon. Comments begin with `$#` and continue to the end of the line. The earlier `##` comment form remains accepted for compatibility.

## Values and variables

The runtime has numbers, strings, booleans (`yes` and `no`), `void`, procedures, allocated memory buffers, fixed-size arrays, dynamic lists, string-keyed tables, and coroutines.

```y_
!#entryuse <ytdio.hly>
dodef classify(score) {
    when score >= 90 {
        give "excellent";
    } else {
        give "keep going";
    }
}

dodef main() {
    stash attempts = 3;
    repeatwhile attempts > 0 {
        writescrn >^ classify(95);
        attempts = attempts - 1;
    }
};
```

`stash` creates a function-local variable initialized to `void`; `stash name = value` provides an initial value. Ordinary assignment updates an existing variable or creates one in the current environment when no variable exists. `!$name` is the explicit custom-variable form and uses the same storage rules. Wrap a custom name in `${...}` after `!$` to include punctuation, spaces, or operator characters; escape `}` and `\` with a backslash.

## Functions and control flow

```y_
!#entryuse <ytdio.hly>
define classify(score)
    when score >= 90 doit
        give "excellent"
    else
        give "keep going"
    done
done

stash attempts = 3
repeatwhile attempts > 0 execute
    writescrn >^ classify(95)
    attempts = attempts - 1
done
```

`dodef procedure_name(...) { ... }` declares a procedure with positional parameters and closures over its defining environment. `voidfunc` declares a procedure intended not to return a value. `dodef main() { ... }` and `voidfunc main() { ... }` are automatic entry points. Function bodies use braces; ordinary statements inside them require semicolons. `when condition { ... } else { ... }` selects a branch. `repeatwhile condition { ... }` repeats while its condition is true. `give` returns a value, `escape` exits a loop, and `stat integer;` sets the process exit status to an integer from 0 through 255. Ordinary executable statements must be inside a function; top-level code is reserved for declarations and imports.

## Typed numeric variables and counted loops

Use `!#integ` for finite whole-number variables and `!#decim` for finite numeric variables. Both declarations use `==` for their initial value. Assignments continue to enforce the declared type.

```y_
!#entryuse <ytdio.hly>
!#integ r == 8
lpdo(!#integ t == 4; t < r; t+)
    writescrn >^ t
done
```

`lpdo(initializer; condition; update)` runs its typed initializer once, checks the condition before each iteration, and applies the update after each completed body. To loop over a variable that already exists, omit the initializer: `lpdo(condition; update)`. The update shorthand `t+` adds one; `t-` subtracts one. The body closes with `done`, and `escape` exits the loop. Like `repeatwhile`, `lpdo` has a one-million-iteration safety limit. Use `t+` with an increasing condition such as `t < r`, or `t-` with a decreasing condition such as `t > 0`. Numeric comparisons and arithmetic accept numeric strings (including text returned by `!#inptype`); the original variable remains a string until an arithmetic update assigns a number.

## Structured exceptions

Use `attempt` with an optional `rescue name doit` handler and optional `ensure doit` cleanup block. At least one of `rescue` or `ensure` is required. `raise(value)` throws any Y_ value; the nearest enclosing rescue receives it in the named variable. An uncaught exception is reported and makes the program fail. The ensure block runs whether the attempt succeeds, is rescued, or propagates an exception.

```y_
!#entryuse <ytdio.hly>
attempt
    raise("something went wrong")
rescue problem doit
    writescrn >^ "Recovered: /:problem:/"
ensure doit
    writescrn >^ "Cleanup always runs"
done
```

## Coroutines

Create a resumable procedure instance with `coroutine(procedure, arguments...)`. The procedure starts on the first `resume(generator)` call. Each `yield value` suspends it and returns that value to the caller; the next resume continues after the yield. `give value` finishes the coroutine and returns its final value from that resume. `coroutinedone(generator)` checks completion, and `iscoroutine(value)` checks the value type. Coroutine execution preserves local variables and supports yields inside `when`, `repeatwhile`, and `lpdo` blocks.

```y_
!#entryuse <ytdio.hly>
define count_from(start)
    stash current = start
    yield current
    current = current + 1
    yield current
    give current
done

stash counter = coroutine(count_from, 5)
writescrn >^ resume(counter)
writescrn >^ resume(counter)
writescrn >^ resume(counter)
writescrn >^ coroutinedone(counter)
```

## Bytecode compiler and virtual machine

Y_ compiles expressions and statement control flow into bytecode and executes them with an internal virtual machine. Expression instructions include value pushes, variable loads, unary and binary operations, procedure calls, short-circuit jumps, and halt. Statement instructions include executing atomic statements, conditional jumps, unconditional jumps, returns, and yields. Branches and counted/conditional loops are compiled to jumps rather than recursively interpreted AST blocks. User procedures are compiled when declared and run through the statement VM.

Coroutines keep a bytecode program counter and resume at the instruction after each `yield`. Branches and loops inside a coroutine are bytecode control flow, so suspension works inside nested `when`, `repeatwhile`, and `lpdo` blocks.

### YBC1 bytecode files

Compile a source file into a portable YBC1 bytecode bundle, then execute it with `ylang`:

```sh
ylang --compile-bytecode program.ysrc -o program.ybc
ylang program.ybc
```

YBC1 stores a versioned header, the source section used for source mapping and operand reconstruction, and a little-endian instruction stream containing opcodes, AST operand IDs, and jump targets. The loader validates the header, size limits, opcodes, operand references, and jump targets before executing the stored instruction stream. The first format intentionally retains the source section because this VM version still uses parsed expression/statement nodes as operands; it is a portable bytecode bundle, not yet a source-independent, AST-free executable.

## Operators

Original operators remain unchanged: `+`, `-`, `*`, `/`, `%`, `==`, `~=`, `<`, `<=`, `>`, `>=`, `both`, `either`, and `invert`.

Additional operators:
- `**` performs right-associative exponentiation.
- `//` performs floor division.
- `..` concatenates two strings.

`+` continues to concatenate two strings as well. Only `void` and `no` are falsey. String positions and lengths are byte-based and zero-indexed; `substring` and `charat` accept negative positions counted from the end. `replace` replaces every non-overlapping match, and `repeat` is limited to a 16 MiB result.

## Built-in functions

- `type(value)` returns `"void"`, `"number"`, `"string"`, `"boolean"`, `"function"`, or `"memory"`.
- `length(text)` returns the number of bytes in a string.
- `tonumber(value)` converts a numeric string to a number and reports invalid input.
- Math: `abs`, `sqrt`, `floor`, `ceil`, `round`, `pow`, `min`, `max`, `sin`, `cos`, `tan`, `log`, and `exp`. Trigonometric functions use radians.
- Predicates: `isnumber`, `isstring`, `isboolean`, and `isvoid` return booleans.
- Strings: `upper`, `lower`, `contains`, `startswith`, `endswith`, `substring`, `charat`, `replace`, `repeat`, and `reverse`.
- Numeric aggregation: `sum(value, ...)` and `average(value, ...)` accept one or more numbers.
- Numeric checks: `isfinite(value)` and `isnan(value)` inspect numeric values.
- Geometry and angles: `hypot(x, y)`, `atan2(y, x)` (radians), `radians(degrees)`, and `degrees(radians)`.
- Numeric helpers: `sign`, `clamp(value, low, high)`, and `lerp(from, to, amount)` (unclamped interpolation).
- `readfile(path)` reads a text file and returns its contents (maximum 16 MiB). `writefile(path, text)` replaces a file; `appendfile(path, text)` appends to it; `fileexists(path)` returns `yes` or `no`. Paths are interpreted relative to the process working directory. These built-ins accept string arguments and report open/read/write failures.
- `timeo(seconds)` pauses execution for the requested duration in seconds. It accepts decimal values and variables, and rejects negative, non-finite, non-numeric, or excessively large durations. It is skipped by `gyy --check` because check mode never executes code.

`name define = yes` checks whether a variable has been defined, even if its value is `void`; use `no` to check that it has not been defined. This operator does not evaluate the variable's value.

## Entries, custom statements, and libraries

Entries enable language syntax and runtime capabilities. Use `!#entryuse <name.hly>` to activate an embedded entry package. The entry system is separate from `!#inclib` and `!#libinc`: entries enable language features, while HLY imports load reusable Y_ source.

```y_
!#entryuse <ytdio.hly>
!#entryuse <ytderr.hly>
writescrn >^ "hello"
errstate <^ "a diagnostic message"
memdesig !$bytes, 32
memwrite(!$bytes, 0, 72)
stash first_byte = memread(!$bytes, 0)
!#inclib %stdlib/math.hly%
```

`writescrn >^` is provided by `ytdio.hly` and prints one value and a newline to standard output. `errstate <^` is provided by `ytderr.hly` and prints one value and a newline to standard error without marking the program as failed. Using either statement without its entry is a compile-time error. `memdesig` creates a zero-filled byte buffer up to 16 MiB; reads and writes use zero-based integer indexes. `!#inclib %path.hly%` imports a `.hly` Header Library Y file embedded in the executable at build time; its path can include folders. `!#libinc "path.hly"` loads an external `.hly` Header Library Y file directly from disk at runtime. Both `!#inclib` and `!#libinc` require `.hly`: `!#inclib` imports a build-embedded library, while `!#libinc` imports an external library file. The old `.yl` extension is no longer accepted. `!#adeq "path.yaq"` loads an external Adequit file into the current environment. Adequits can import `.hly` libraries, perform calculations, and define procedures that the importing `.ysrc` file can call.

### Header Library Y (`.hly`) and Adequits (`.yaq`)

System entry packages are kept in `yinclude/` in the source tree and installed to `/usr/yinclude` by `make install` (or to `$(DESTDIR)$(Y_INCLUDE_DIR)` when packaging). The build also embeds these files into `ylang` and native programs, so the installed compiler does not need to reopen an entry package each time a program runs. `yinclude/ytdio.hly` provides reusable helpers including `ytdio_print`, `ytdio_read`, `ytdio_read_nonempty`, and `ytdio_confirm`; `yinclude/ytderr.hly` provides diagnostic helper procedures. The primitive statements remain backed by the runtime.

`.hly` means **Header Library Y**. A `.hly` file can also be registered as an entry package and enabled with `!#entryuse <name.hly>`; the standard `ytdio.hly` and `ytderr.hly` entries respectively enable console output/input and error output. Entry packages are embedded at build time and are not ordinary text includes. These reusable library files are discovered and embedded by both build systems; `!#inclib %stdlib/math.hly%` executes the selected library in the current environment.

An **Adequit** is a `.yaq` executable helper file. Load it from a `.ysrc` program with `!#adeq "path/to/helper.yaq"`. The Adequit runs in the importing program's environment, so it can import `.hly` libraries, calculate or determine values, and define procedures that the `.ysrc` program can call afterward. For example, `examples/quicktools.yaq` imports `stdlib/math.hly` and defines `quick_bound` and `quick_grade`; `examples/adequit_demo.ysrc` is the short program that uses them. Adequit imports are external files and use paths relative to the process working directory, like `!#libinc`. Nested source imports have a depth limit of 64.

## Modules and explicit exports

Import a `.ysrc` module with `import "path.ysrc" as alias`. Each imported module runs in its own environment; its private variables are not added to the importing program. A module exposes only names listed with `export name`. The imported module value is a table, so use `tableget(module, "name")` to retrieve an export and call exported procedures normally. Module paths are resolved relative to the process working directory.

```y_
!#entryuse <ytdio.hly>
import "math_tools.ysrc" as math_tools
stash answer = tableget(math_tools, "add")(20, 22)
writescrn >^ answer
```

A module file can declare:

```y_
define add(left, right)
    give left + right
done
stash private_value = "not exported"
export add
```

Only `add` is visible through the imported module table; `private_value` remains private. Exports must refer to names defined in the module and are declared at module scope.

## Reading input

Use `!#inptype("prompt")` (or `!#inptype "prompt"`) as an expression to display a prompt, read one line from standard input, and return the entered text as a string. Both forms require `!#entryuse <ytdio.hly>`. Numeric comparisons and arithmetic accept numeric input strings directly. String literals support `/:name:/` interpolation, inserting the current value of `name`:

```y_
!#entryuse <ytdio.hly>
stash username = !#inptype("")
writescrn >^ "Hello, /:username:/"
```

The prompt must be a quoted string. End-of-file before any characters are read returns `void`.

## Interactive mode

Run `./ylang` with no arguments to evaluate one-line snippets in a persistent environment. Run `./ylang path/to/script.ysrc` to execute a source file.

Y_ keeps its own vocabulary. It does not use conventional `print`, `let`, `if`, `while`, or `return` keywords. The expression bytecode VM is implemented, while whole-program bytecode compilation remains in progress.
