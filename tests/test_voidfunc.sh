#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
executable="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors" "$executable"' EXIT
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
voidfunc greet(person) {
    $# A voidfunc can use brace blocks and Y_ comments.
    writescrn >^ "Hello, " .. person;
};
voidfunc main() {
    greet("Y_");
    greet("again");
    stash result = greet("third");
    writescrn >^ type(result);
};
EOF
./gyy --check "$source_file"
./gyy "$source_file" -o "$executable"
"$executable" >"$output" 2>"$errors"
expected="$(printf 'Hello, Y_\nHello, again\nHello, third\nvoid')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: voidfunc declarations did not execute as void-returning procedures" >&2
    exit 1
fi
echo "PASS: automatic voidfunc main, voidfunc calls, brace bodies, and $# comments"
