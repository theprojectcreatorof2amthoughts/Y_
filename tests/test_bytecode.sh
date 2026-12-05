#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT
cat > "$source_file" <<'EOF'
writescrn >^ 2 + 3 * 4
writescrn >^ 2 ** 3 ** 2
writescrn >^ no both (1 / 0 == 1)
writescrn >^ yes either (1 / 0 == 1)
stash present = void
writescrn >^ present define = yes
writescrn >^ missing define = no
define multiply_add(left, right, extra)
    give left * right + extra
done
writescrn >^ multiply_add(6, 7, 1)
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf '14\n512\nno\nyes\nyes\nyes\n43')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: bytecode VM expression evaluation produced unexpected output" >&2
    exit 1
fi
echo "PASS: expression compilation, stack execution, precedence, calls, and short-circuit jumps"
