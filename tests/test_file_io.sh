#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
temp_dir="$(mktemp -d)"
data_file="$temp_dir/data.txt"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"; rm -rf "$temp_dir"' EXIT
cat > "$source_file" <<EOF
!#entryuse <ytdio.hly>;
dodef main() {
stash path = "$data_file";
writescrn >^ fileexists(path);
writefile(path, "hello");
writescrn >^ readfile(path);
appendfile(path, " world");
writescrn >^ readfile(path);
writescrn >^ fileexists(path);
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'no\nhello\nhello world\nyes')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: file I/O builtins produced unexpected output" >&2
    exit 1
fi
cat > "$source_file" <<EOF

dodef main() {
readfile("$data_file.missing");
};
EOF
if ./ylang "$source_file" >/dev/null 2>"$errors"; then
    echo "FAIL: readfile accepted a missing file" >&2
    exit 1
fi
grep -q 'could not open file for reading' "$errors"
echo "PASS: text file I/O, append, existence checks, and error handling"
