#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
stash outcome = "not-caught";
attempt {
    when yes {
        raise("expected failure");
    }; else {
        writescrn >^ "wrong branch";
    };
    writescrn >^ "unreachable";
} rescue problem {
    outcome = problem;
    writescrn >^ "caught: /:problem:/";
} ensure {
    writescrn >^ "cleanup";
};
writescrn >^ outcome;
};
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'caught: expected failure\ncleanup\nexpected failure')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: attempt/rescue/ensure produced unexpected output" >&2
    exit 1
fi
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>;
dodef main() {
attempt {
    raise("unhandled");
} ensure {
    writescrn >^ "cleanup after unhandled exception";
};
};
EOF
if ./ylang "$source_file" >"$output" 2>"$errors"; then
    echo "FAIL: uncaught exception returned success" >&2
    exit 1
fi
grep -q 'cleanup after unhandled exception' "$output"
grep -q 'uncaught exception: unhandled' "$errors"
echo "PASS: exception capture, nested blocks, ensure, and uncaught propagation"
