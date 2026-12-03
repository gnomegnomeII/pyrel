#!/bin/sh
set -e
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cmake --build "$root/build"
exe="$root/build/k"
"$exe" test "$root"/tests/*.k
