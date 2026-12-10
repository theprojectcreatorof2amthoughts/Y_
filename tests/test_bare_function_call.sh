#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
executable="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors" "$executable"' EXIT

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
dodef main() {
    define helper() {
        writescrn >^ "bare-call-ok";
    };
    helper;
}
EOF

./gyy --check "$source_file"
./gyy "$source_file" -o "$executable"
"$executable" >"$output" 2>"$errors"
if [ "$(cat "$output")" != "bare-call-ok" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: bare zero-argument function call did not execute" >&2
    exit 1
fi
echo "PASS: zero-argument functions can be called with or without parentheses"
