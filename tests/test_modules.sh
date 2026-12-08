#!/bin/sh
set -eu
module_file="$(mktemp --suffix=.ysrc)"
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$module_file" "$source_file" "$output" "$errors"' EXIT
cat > "$module_file" <<'EOF'
define add(left, right) {
    give left + right;
};
define label() {
    give "public module";
};
define secret() {
    give "private module";
};
export add;
export label;
EOF
cat > "$source_file" <<EOF
!#entryuse <ytdio.hly>;
import "$module_file" as utilities;
dodef main() {
    writescrn >^ tableget(utilities, "label")();
    writescrn >^ tableget(utilities, "add")(20, 22);
    writescrn >^ tablehas(utilities, "secret");
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'public module\n42\nno')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: explicit module import/export produced unexpected output" >&2
    exit 1
fi
cat > "$source_file" <<EOF
!#entryuse <ytdio.hly>;
import "$module_file" as utilities;
dodef main() {
    writescrn >^ tableget(utilities, "missing");
};
EOF
./ylang "$source_file" >"$output" 2>"$errors"
if [ "$(cat "$output")" != "void" ]; then
    echo "FAIL: private or missing module members were exposed" >&2
    exit 1
fi
echo "PASS: isolated module loading, explicit exports, private names, and exported procedures"
