#!/bin/sh
set -eu

source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
writescrn >^ "Hello from Y_!"
writescrn("The HLY procedure is callable")
stash inp = !#inptype "Enter name: "
writescrn >^ "Welcome " .. inp
EOF

./gyy --check "$source_file"
printf 'Ada\n' | ./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'Hello from Y_!\nThe HLY procedure is callable\nEnter name: Welcome Ada')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: ytdio output/input did not work" >&2
    exit 1
fi

cat > "$source_file" <<'EOF'
writescrn >^ "must fail without ytdio"
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted writescrn without ytdio" >&2
    exit 1
fi
grep -q 'writescrn requires !#entryuse <ytdio.hly>' "$errors"

cat > "$source_file" <<'EOF'
stash name = !#inptype("Name: ")
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted !#inptype without ytdio" >&2
    exit 1
fi
grep -q '!#inptype requires !#entryuse <ytdio.hly>' "$errors"

cat > "$source_file" <<'EOF'
!#entryuse <ytderr.hly>
errstate <^ "diagnostic"
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
grep -qx 'diagnostic' "$errors"

cat > "$source_file" <<'EOF'
errstate <^ "must fail without ytderr"
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted errstate without ytderr" >&2
    exit 1
fi
grep -q 'errstate requires !#entryuse <ytderr.hly>' "$errors"

cat > "$source_file" <<'EOF'
!#entryuse <not_an_entry.hly>
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted an unknown entry" >&2
    exit 1
fi
grep -q "unknown embedded entry 'not_an_entry.hly'" "$errors"

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
ytdio_print("helper output")
stash entered = ytdio_read("Helper input: ")
writescrn >^ "Received: " .. entered
EOF
./gyy --check "$source_file"
printf 'Ada\n' | ./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'helper output\nHelper input: Received: Ada')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: ytdio helper procedures did not work" >&2
    exit 1
fi

cat > "$source_file" <<'EOF'
!#entryuse <ytderr.hly>
ytderr_print("helper diagnostic")
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
grep -qx 'helper diagnostic' "$errors"

echo "PASS: ytdio/ytderr entry gating, input syntax, and unknown-entry diagnostics"
