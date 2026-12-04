#!/bin/sh
set -e
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cmake --build "$root/build"
exe="$root/build/pyrel"
"$exe" test "$root"/tests/*.pyl
