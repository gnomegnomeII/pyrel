#!/bin/sh
set -e
cd "$(dirname "$0")"
CC=${PYREL_CC:-cc}
SRC=src
OUT=pyrel

SOURCES="
$SRC/util.c $SRC/crtshim.c $SRC/runtime.c $SRC/regions.c
$SRC/lexer.c $SRC/ast.c $SRC/parser.c $SRC/resolver.c $SRC/interp.c
$SRC/pyasm.c $SRC/pylink.c $SRC/emit.c $SRC/codegen.c $SRC/fastgen.c
$SRC/ir.c $SRC/irgen.c $SRC/ira.c $SRC/iremit.c
$SRC/http.c $SRC/json.c $SRC/osmod.c $SRC/regex.c $SRC/csvmod.c
$SRC/format.c $SRC/analyze.c $SRC/hashmod.c $SRC/mathx.c $SRC/server.c
$SRC/pathmod.c $SRC/parallel.c $SRC/clockns.c $SRC/vm.c
$SRC/embed.c $SRC/driver.c $SRC/main.c
"

case "$(uname -s)" in
  Darwin)          SUFFIX=.out; MACOS=1; SOCK= ;;
  MINGW*|MSYS*|CYGWIN*) SUFFIX=.exe; MACOS=0; SOCK=-lws2_32 ;;
  *)               SUFFIX=;     MACOS=0; SOCK= ;;
esac

$CC -std=c11 -O2 -Wall -Wextra -I$SRC -Iembed \
  $SOURCES \
  -DPYREL_SRC_DIR="\"$PWD/src\"" -DPYREL_PROJECT_DIR="\"$PWD\"" \
  -DPYREL_CC="\"$CC\"" -DPYREL_EXE_SUFFIX="\"$SUFFIX\"" -DPYREL_MACOS=$MACOS \
  -o $OUT -lm $SOCK

echo "built $OUT"
