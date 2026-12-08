#!/bin/sh
set -eu
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT INT TERM
cat > "$tmp/oxy_stat.ysrc" <<'Y_SOURCE'
!#entryuse <oxy.hly>;
dodef main() {
    stash ticks = 0;
    again:- {
        ticks = ticks + 1;
    };
    when ticks < 3 {
        oxy again;
    } else {
        stat 19;
    };
    stat ticks;
};
Y_SOURCE
./gyy --check "$tmp/oxy_stat.ysrc"
./gyy "$tmp/oxy_stat.ysrc" -o "$tmp/oxy_stat"
set +e
"$tmp/oxy_stat"
status=$?
set -e
test "$status" -eq 3
cat > "$tmp/legacy.ysrc" <<'Y_SOURCE'
define legacy()
    stat 0
done
Y_SOURCE
if ./gyy --check "$tmp/legacy.ysrc" >/dev/null 2>&1; then
    echo "FAIL: legacy done syntax was accepted" >&2
    exit 1
fi
cat > "$tmp/top_level.ysrc" <<'Y_SOURCE'
stash not_allowed = 1;
dodef main() {
    stat 0;
};
Y_SOURCE
if ./gyy --check "$tmp/top_level.ysrc" >/dev/null 2>&1; then
    echo "FAIL: top-level executable statement was accepted" >&2
    exit 1
fi
cat > "$tmp/missing_semicolon.ysrc" <<'Y_SOURCE'
dodef main() {
    stat 0
};
Y_SOURCE
if ./gyy --check "$tmp/missing_semicolon.ysrc" >/dev/null 2>&1; then
    echo "FAIL: missing semicolon was accepted" >&2
    exit 1
fi

cat > "$tmp/undefined_label.ysrc" <<'Y_SOURCE'
!#entryuse <oxy.hly>;
dodef main() {
    oxy missing;
};
Y_SOURCE
if ./gyy --check "$tmp/undefined_label.ysrc" >/dev/null 2>&1; then
    echo "FAIL: undefined OXY label was accepted" >&2
    exit 1
fi
cat > "$tmp/duplicate_label.ysrc" <<'Y_SOURCE'
!#entryuse <oxy.hly>;
dodef main() {
    repeated:- {
    };
    repeated:- {
    };
};
Y_SOURCE
if ./gyy --check "$tmp/duplicate_label.ysrc" >/dev/null 2>&1; then
    echo "FAIL: duplicate OXY label was accepted" >&2
    exit 1
fi
cat > "$tmp/cross_function_label.ysrc" <<'Y_SOURCE'
!#entryuse <oxy.hly>;
define helper() {
    private_label:- {
    };
};
dodef main() {
    oxy private_label;
};
Y_SOURCE
if ./gyy --check "$tmp/cross_function_label.ysrc" >/dev/null 2>&1; then
    echo "FAIL: OXY jump crossed a function boundary" >&2
    exit 1
fi

echo "PASS: oxy labels/jumps, stat exit status, strict blocks, and semicolon enforcement"
