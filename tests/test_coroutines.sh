#!/bin/sh
set -eu
source_file="$(mktemp --suffix=.ysrc)"
output="$(mktemp)"
errors="$(mktemp)"
trap 'rm -f "$source_file" "$output" "$errors"' EXIT
cat > "$source_file" <<'EOF'
!#entryuse <ytdio.hly>
define sequence(start)
    stash n = start
    yield n
    n = n + 1
    yield n
    lpdo(!#integ i == 0; i < 2; i+)
        yield n + i
    done
    give n
done
stash gen = coroutine(sequence, 10)
writescrn >^ iscoroutine(gen)
writescrn >^ coroutinedone(gen)
writescrn >^ resume(gen)
writescrn >^ resume(gen)
writescrn >^ resume(gen)
writescrn >^ resume(gen)
writescrn >^ resume(gen)
writescrn >^ coroutinedone(gen)
writescrn >^ resume(gen)
define choose(value)
    when value > 0 doit
        yield value
    else
        yield 0
    done
    give 1
done
stash choice = coroutine(choose, -5)
writescrn >^ resume(choice)
writescrn >^ resume(choice)
writescrn >^ coroutinedone(choice)
define nested_flow(limit)
    stash i = 0
    repeatwhile i < limit execute
        when i == 1 doit
            i = i + 1
            yield i
        else
            yield i
        done
        i = i + 1
    done
    give i
done
stash nested = coroutine(nested_flow, 3)
writescrn >^ resume(nested)
writescrn >^ resume(nested)
writescrn >^ resume(nested)
writescrn >^ resume(nested)
writescrn >^ coroutinedone(nested)
EOF
./gyy --check "$source_file"
./ylang "$source_file" >"$output" 2>"$errors"
expected="$(printf 'yes\nno\n10\n11\n11\n12\n11\nyes\nvoid\n0\n1\nyes\n0\n2\n3\nvoid\nyes')"
if [ "$(cat "$output")" != "$expected" ]; then
    cat "$output"
    cat "$errors" >&2
    echo "FAIL: coroutine resume/yield produced unexpected output" >&2
    exit 1
fi
echo "PASS: bytecode-backed generators, nested branches and loops, suspension, completion, and return values"
