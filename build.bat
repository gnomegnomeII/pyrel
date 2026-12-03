@echo off
setlocal
set CC=gcc
if not "%K_CC%"=="" set CC=%K_CC%
set SRC=src
set OUT=k.exe
set SRCDIR=%CD:\=/%/src
set PROJDIR=%CD:\=/%
%CC% -std=c11 -O2 -I%SRC% -Iembed ^
  %SRC%\util.c %SRC%\regions.c %SRC%\runtime.c %SRC%\lexer.c %SRC%\ast.c ^
  %SRC%\parser.c %SRC%\resolver.c %SRC%\interp.c %SRC%\codegen.c %SRC%\vm.c ^
  %SRC%\http.c %SRC%\json.c %SRC%\osmod.c %SRC%\regex.c %SRC%\csvmod.c ^
  %SRC%\format.c %SRC%\analyze.c %SRC%\hashmod.c %SRC%\mathx.c %SRC%\server.c ^
  %SRC%\pathmod.c %SRC%\embed.c %SRC%\driver.c %SRC%\main.c ^
  -DK_SRC_DIR=\"%SRCDIR%\" -DK_PROJECT_DIR=\"%PROJDIR%\" -DK_CC=\"%CC%\" ^
  -DK_EXE_SUFFIX=\".exe\" -DK_MACOS=0 -o %OUT% -lm -lws2_32
if errorlevel 1 exit /b 1
echo built %OUT%
