# Runtime Expansion Roadmap

This roadmap tracks the next major Y_ runtime capabilities. These are implementation targets, not claims that the features are already available.

## Phase 1 — Collections and practical I/O

- **Tables:** associative key/value collections with string and numeric keys, lookup, assignment, membership checks, deletion, and iteration support.
- **Arrays and lists:** ordered collections with zero-based indexing, append, insertion, removal, and length.
- **File I/O:** bounded text/binary file reads and writes, append mode, existence checks, and clear error reporting.

Tables and arrays will be distinct types. Tables model keyed records/maps; arrays preserve element order and use integer indexes. Both will be usable as ordinary Y_ values and passed to procedures.

## Phase 2 — Execution model

- **Coroutines:** resumable execution contexts with explicit creation, resume, yield, completion, and error states. A coroutine must preserve its local environment and instruction position between resumes.
- **Structured exceptions:** raise/catch/finally-style control flow with deterministic propagation through procedure calls. `errstate` remains a diagnostic output statement, not an exception.

Coroutines require resumable execution rather than simply wrapping the existing synchronous procedure call.

## Phase 3 — Bytecode

- Define a versioned Y_ bytecode format and instruction set.
- Compile parsed Y_ programs into bytecode.
- Add a VM with checked stack operations, call frames, source locations, and deterministic error reporting.
- Keep the tree-walk interpreter available as a reference/debug execution mode until the VM passes the same conformance suite.
- Add bytecode verification and a documented file format before treating compiled bytecode as stable.

## Phase 4 — Module system

- **Explicit exports and imports:** module-level declarations, named exports, aliases, and isolated module environments.
- Preserve existing `.hly`, `.yaq`, and `.ysrm` workflows while introducing the module system; compatibility behavior must be covered by tests.

## Compatibility and acceptance criteria

- Keep Y_'s vocabulary and statement style; do not replace it with C-like keywords.
- Keep `gyy --check`, the interpreter, and native compilation behavior working.
- Every feature requires interpreter tests, compiler/check-mode coverage where applicable, documentation, and examples.
- No feature is considered supported until its implementation and regression tests land.