#!/bin/sh
set -e
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
prefix=${1:-"$root/install"}
cmake -S "$root" -B "$root/build"
cmake --build "$root/build" --config Release
cmake --install "$root/build" --prefix "$prefix"
echo "pyrel installed to $prefix/bin"
echo "Add $prefix/bin to PATH and set PYREL_HOME=$prefix for the installed stdlib."
