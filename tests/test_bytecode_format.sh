#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
bytecode_file="$(mktemp --suffix=.ybc)"
output="$(mktemp)"
errors="$(mktemp)"
bad_file="$(mktemp --suffix=.ybc)"
trap 'rm -f "$source_file" "$bytecode_file" "$output" "$errors" "$bad_file"' EXIT
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
stash total = 0;
lpdo(!#integ i == 1; i <= 5; i+) {
    total = total + i;
};
define describe(value) {
    when value > 10 {
        give "large";
    }; else {
        give "small";
    };
};
writescrn >^ total;
writescrn >^ describe(total);
writescrn >^ 2 ** 3 ** 2;
};
EOF
./ylang --compile-bytecode "$source_file" -o "$bytecode_file"
./ylang "$bytecode_file" >"$output" 2>"$errors"
expected="$(printf '15\nlarge\n512')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: YBC loader output differs from source execution" >&2
    exit 1
fi
printf 'YBC' > "$bad_file"
if ./ylang "$bad_file" > /dev/null 2>&1; then
    echo "FAIL: malformed YBC header was accepted" >&2
    exit 1
fi
cp "$bytecode_file" "$bad_file"
source_size="$(wc -c < "$source_file" | tr -d ' ')"
printf '\000' | dd of="$bad_file" bs=1 seek="$((20 + source_size))" count=1 conv=notrunc 2>/dev/null
if ./ylang "$bad_file" > /dev/null 2>&1; then
    echo "FAIL: unsupported YBC opcode was accepted" >&2
    exit 1
fi
echo "PASS: YBC1 serialization, bytecode loading, execution, and malformed-file rejection"
