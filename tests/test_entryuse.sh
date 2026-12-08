#!/bin/sh
set -eu

source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
writescrn >^ "Hello from Y_!";
stash inp = !#inptype "Enter name: ";
writescrn >^ "Welcome " .. inp;
};
EOF

./gyy --check "$source_file"
printf 'Ada\n' | ./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'Hello from Y_!\nEnter name: Welcome Ada')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: ytdio output/input did not work" >&2
    exit 1
fi

cat > "$source_file" <<'EOF'

dodef main() {
writescrn >^ "must fail without ytdio";
};
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted writescrn without ytdio" >&2
    exit 1
fi
grep -q 'writescrn requires !#entryuse <ytdio.hly>' "$errors"

cat > "$source_file" <<'EOF'

dodef main() {
stash name = !#inptype("Name: ");
};
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted !#inptype without ytdio" >&2
    exit 1
fi
grep -q '!#inptype requires !#entryuse <ytdio.hly>' "$errors"

cat > "$source_file" <<'EOF'
!#entryuse <ytderr.hly>;
dodef main() {
errstate <^ "diagnostic";
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
grep -qx 'diagnostic' "$errors"

cat > "$source_file" <<'EOF'

dodef main() {
errstate <^ "must fail without ytderr";
};
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted errstate without ytderr" >&2
    exit 1
fi
grep -q 'errstate requires !#entryuse <ytderr.hly>' "$errors"

cat > "$source_file" <<'EOF'
!#entryuse <not_an_entry.hly>;
dodef main() {

};
EOF
if ./gyy --check "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: gyy --check accepted an unknown entry" >&2
    exit 1
fi
grep -q "unknown embedded entry 'not_an_entry.hly'" "$errors"

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
ytdio_print("helper output");
stash entered = ytdio_read("Helper input: ");
writescrn >^ "Received: " .. entered;
};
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
!#entryuse <ytderr.hly>;
dodef main() {
ytderr_print("helper diagnostic");
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
grep -qx 'helper diagnostic' "$errors"

echo "PASS: ytdio/ytderr entry gating, input syntax, and unknown-entry diagnostics"

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
ytdio_write_success("ready");
ytdio_write_two_column("key", "value");
ytdio_write_menu_item("1", "Open");
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf '[OK] ready\nkey | value\n[1] Open')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: expanded ytdio formatting helpers did not work" >&2
    exit 1
fi

cat > "$source_file" <<'EOF'
!#entryuse <ytderr.hly>;
dodef main() {
ytderr_code("E_INPUT", "missing input");
ytderr_report_argument_required("username");
stash valid = ytderr_check_range(5, 1, 10, "count");
stash prefix = ytderr_check_prefix("ytdio.hly", "ytdio", "entry");
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
grep -qx '\[E_INPUT\] missing input' "$errors"
grep -qx 'required argument is missing: username' "$errors"
