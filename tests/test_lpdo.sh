#!/bin/sh
set -eu

source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
!#integ r == 8;
lpdo(!#integ t == 4; t < r; t+) {
    writescrn >^ t;
};
!#integ count == 3;
lpdo(!#integ down == count; down > 0; down-) {
    writescrn >^ down;
};
!#decim threshold == 3.5;
lpdo(!#decim decimal_value == 1.5; decimal_value < threshold; decimal_value+) {
    writescrn >^ decimal_value;
};
};
EOF

./gyy --check "$source_file"
./ylang "$source_file" >"$output"
expected=$(printf '4\n5\n6\n7\n3\n2\n1\n1.5\n2.5')
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    echo "FAIL: lpdo did not produce the expected counted-loop output" >&2
    exit 1
fi

printf '%s\n' 'dodef main() { !#integ fractional == 1.5; };' > "$source_file"
if ./ylang "$source_file" > /dev/null 2>"$errors"; then
    echo "FAIL: !#integ accepted a fractional initializer" >&2
    exit 1
fi
grep -q '!#integ requires a finite whole number' "$errors"

printf '%s\n' 'dodef main() { !#decim invalid == "2.5"; };' > "$source_file"
if ./ylang "$source_file" > /dev/null 2>"$errors"; then
    echo "FAIL: !#decim accepted a string initializer" >&2
    exit 1
fi
grep -q '!#decim requires a finite number' "$errors"

echo "PASS: lpdo supports typed integer/decimal initialization, conditions, and increment/decrement"

# Existing-variable lpdo, numeric input, and string interpolation.
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
!#entryuse <ytderr.hly>;
dodef main() {
stash val = !#inptype("Enter any Number:");
!#integ n == 4;
when val > n {
    lpdo(val > n; val-) {
        writescrn >^ val;
    };
}; else {
    errstate <^ "Error: /:val:/ is not bigger than /:n:/!";
};
};
EOF

./gyy --check "$source_file"
printf '6\n' | ./ylang "$source_file" >"$output"
expected=$(printf 'Enter any Number:6\n5')
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    echo "FAIL: lpdo did not iterate an existing numeric-input variable" >&2
    exit 1
fi

printf '3\n' | ./ylang "$source_file" >"$output" 2>"$errors"
grep -q 'Error: 3 is not bigger than 4!' "$errors"
if [ "$(cat "$output")" != 'Enter any Number:' ]; then
    cat "$output"
    echo "FAIL: input prompt output changed" >&2
    exit 1
fi

echo "PASS: lpdo supports existing variables, numeric input, and interpolation"

