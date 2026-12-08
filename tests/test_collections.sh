#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
stash values = list("first", 2, yes);
writescrn >^ type(values);
writescrn >^ length(values);
writescrn >^ listget(values, 1);
listset(values, 1, "second");
listpush(values, 3);
writescrn >^ length(values);
writescrn >^ listpop(values);
writescrn >^ listget(values, 1);
stash shared = values;
listpush(shared, "shared");
writescrn >^ length(values);
stash data = table();
tableset(data, "name", "Y_");
tableset(data, "version", 2);
writescrn >^ type(data);
writescrn >^ tableget(data, "name");
writescrn >^ tablehas(data, "version");
writescrn >^ length(data);
writescrn >^ length(tablekeys(data));
writescrn >^ islist(values);
writescrn >^ istable(data);
stash fixed = array(3, "unset");
arrayset(fixed, 1, "middle");
writescrn >^ type(fixed);
writescrn >^ length(fixed);
writescrn >^ arrayget(fixed, 1);
writescrn >^ arrayget(fixed, 2);
writescrn >^ isarray(fixed);
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'list\n3\n2\n4\n3\nsecond\n4\ntable\nY_\nyes\n2\n2\nyes\nyes\narray\n3\nmiddle\nunset\nyes')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: list/table builtins produced unexpected output" >&2
    exit 1
fi
cat > "$source_file" <<'EOF'

dodef main() {
stash values = list(1);
listget(values, 2);
};
EOF
if ./ylang "$source_file" >/dev/null 2>"$errors"; then
    echo "FAIL: listget accepted an out-of-range index" >&2
    exit 1
fi
grep -q 'list index out of bounds' "$errors"
echo "PASS: list/table creation, mutation, lookup, identity, and bounds checking"
