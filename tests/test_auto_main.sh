#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
executable="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors" "$executable"' EXIT

run_case() {
    expected="$1"
    ./gyy --check "$source_file"
    ./gyy "$source_file" -o "$executable"
    "$executable" >"$output" 2>"$errors"
    actual="$(cat "$output")"
    if [ "$actual" != "$expected" ]; then
        printf '%s\n' "$actual"
        cat "$errors" >&2
        echo "FAIL: unexpected automatic main entry behavior" >&2
        exit 1
    fi
}

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
dodef helper() {
    writescrn >^ "helper called";
}
dodef main() {
    writescrn >^ "dodef main called";
    helper();
}
EOF
run_case "$(printf 'dodef main called\nhelper called')"

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
define main() {
    writescrn >^ "define main must not auto-run";
}
EOF
run_case ""

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
voidfunc main() {
    writescrn >^ "voidfunc main called";
}
EOF
run_case "voidfunc main called"

cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
dodef main() {
    stash allowed = yes;
    when allowed == yes {
        writescrn >^ "when branch";
    } else {
        writescrn >^ "else branch";
    }
}
EOF
run_case "when branch"

echo "PASS: dodef and voidfunc main auto-run; define main does not; when/else blocks need no trailing semicolons"
