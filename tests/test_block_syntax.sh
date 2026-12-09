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
    stash np == !#inptype "Enter Name:";
    when np == "admin" {
        writescrn >^ "HI"
    };
    else {
        writescrn >^ "Unknown name"
    };
}
EOF

./gyy --check "$source_file"
./gyy "$source_file" -o "$executable"
printf 'admin\n' | "$executable" >"$output" 2>"$errors"
grep -qx 'HI' "$output"
printf 'guest\n' | "$executable" >"$output" 2>"$errors"
grep -qx 'Unknown name' "$output"

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>

define outer() {
    define inner() {
        writescrn >^ "nested"
    };
    inner();
}
EOF
./gyy --check "$source_file"
echo "PASS: stash == input, when/else terminators, optional final statements, and nested declaration semicolons"
