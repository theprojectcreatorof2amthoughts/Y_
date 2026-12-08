#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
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
stash total = 0
lpdo(!#integ i == 0; i < 6; i+)
    when i == 3 doit
        escape
    done
    total = total + i
done
writescrn >^ total
define sum_to(limit)
    stash result = 0
    lpdo(!#integ n == 1; n <= limit; n+)
        result = result + n
    done
    give result
done
writescrn >^ sum_to(5)
stash countdown = 3
repeatwhile countdown > 0 execute
    countdown = countdown - 1
done
writescrn >^ countdown
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf '14\n512\nno\nyes\nyes\nyes\n43\n3\n15\n0')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: bytecode VM expression evaluation produced unexpected output" >&2
    exit 1
fi
echo "PASS: expression and statement bytecode, branches, loops, escape, procedure returns, and short-circuit jumps"
