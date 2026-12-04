@echo off
setlocal
set CC=gcc
if not "%PYREL_CC%"=="" set CC=%PYREL_CC%
set SRC=src
set OUT=pyrel.exe
set SRCDIR=%CD:\=/%/src
set PROJDIR=%CD:\=/%/pyrel

%CC% -std=c11 -O2 -Wall -Wextra -I%SRC% -Iembed ^
  %SRC%\util.c %SRC%\crtshim.c %SRC%\runtime.c %SRC%\regions.c ^
  %SRC%\lexer.c %SRC%\ast.c %SRC%\parser.c %SRC%\resolver.c %SRC%\interp.c ^
  %SRC%\pyasm.c %SRC%\pylink.c %SRC%\emit.c %SRC%\codegen.c %SRC%\fastgen.c ^
  %SRC%\ir.c %SRC%\irgen.c %SRC%\ira.c %SRC%\iremit.c ^
  %SRC%\http.c %SRC%\json.c %SRC%\osmod.c %SRC%\regex.c %SRC%\csvmod.c ^
  %SRC%\format.c %SRC%\analyze.c %SRC%\hashmod.c %SRC%\mathx.c %SRC%\server.c ^
  %SRC%\pathmod.c %SRC%\parallel.c %SRC%\clockns.c %SRC%\vm.c ^
  %SRC%\embed.c %SRC%\driver.c %SRC%\main.c ^
  -DPYREL_SRC_DIR=\"%SRCDIR%\" -DPYREL_PROJECT_DIR=\"%PROJDIR%\" -DPYREL_CC=\"%CC%\" ^
  -DPYREL_EXE_SUFFIX=\".exe\" -DPYREL_MACOS=0 -o %OUT% -lm -lws2_32
if errorlevel 1 exit /b 1
echo built %OUT%
