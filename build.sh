#!/bin/sh
set -e
cd "$(dirname "$0")"
CC=${K_CC:-cc}
SRC=src
OUT=k
$CC -std=c11 -O2 -I$SRC -Iembed \
  $SRC/util.c $SRC/regions.c $SRC/runtime.c $SRC/lexer.c $SRC/ast.c \
  $SRC/parser.c $SRC/resolver.c $SRC/interp.c $SRC/codegen.c $SRC/vm.c \
  $SRC/http.c $SRC/json.c $SRC/osmod.c $SRC/regex.c $SRC/csvmod.c \
  $SRC/format.c $SRC/analyze.c $SRC/hashmod.c $SRC/mathx.c $SRC/server.c \
  $SRC/pathmod.c $SRC/embed.c $SRC/driver.c $SRC/main.c \
  -DK_SRC_DIR="\"$PWD/src\"" -DK_PROJECT_DIR="\"$PWD\"" -DK_CC="\"$CC\"" \
  -DK_EXE_SUFFIX="\"\"" -DK_MACOS=0 -o $OUT -lm
echo "built $OUT"
