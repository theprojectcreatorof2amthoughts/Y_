#!/bin/sh
set -eu

output="$(mktemp)"
bad_source="$(mktemp --suffix=.ysrc)"
trap 'rm -f "$output" "$bad_source"' EXIT

if ! ./gyy --check tests/timeo.ysrc; then
    echo "FAIL: gyy --check rejected the timeo builtin"
    exit 1
fi

if ! ./ylang tests/timeo.ysrc >"$output"; then
    cat "$output"
    echo "FAIL: timeo did not execute successfully"
    exit 1
fi
if ! grep -qx "timeo-ok" "$output"; then
    cat "$output"
    echo "FAIL: program did not continue after timeo"
    exit 1
fi

printf 'dodef main() { timeo(-0.1); };\n' > "$bad_source"
if ./ylang "$bad_source" > /dev/null 2>"$output"; then
    echo "FAIL: timeo accepted a negative duration"
    exit 1
fi
if ! grep -q "timeo duration must be a finite, non-negative number" "$output"; then
    cat "$output"
    echo "FAIL: timeo did not explain the invalid duration"
    exit 1
fi

printf 'dodef main() { timeo("0.1"); };\n' > "$bad_source"
if ./ylang "$bad_source" > /dev/null 2>"$output"; then
    echo "FAIL: timeo accepted a string duration"
    exit 1
fi
if ! grep -q "expected a number" "$output"; then
    cat "$output"
    echo "FAIL: timeo did not reject a non-numeric duration"
    exit 1
fi

echo "PASS: timeo accepts decimal variables and rejects invalid durations"
