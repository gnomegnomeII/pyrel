# Pyrel

Pyrel is a small language that turns `.pyl` files into x86-64 programs without
borrowing a C compiler. The lexer, parser, interpreter, bytecode VM, SSA
lowering, assembler and linker all live in one C codebase. `pyrel build` writes
an executable you can run straight away.

It reads like Python. It behaves like a systems tool: no heap per object, no
collector, no JIT warming up in the background, no compiler hiding in the
background.

## Build and run

Building the compiler needs a C11 compiler and CMake:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 8
```

On Windows with MinGW, add `-G "MinGW Makefiles"` to the first command. The
result is `build/pyrel` (`build/pyrel.exe` on Windows). After that, Pyrel builds
programs by itself — the assembler and linker are part of the executable.

```sh
pyrel run hello.pyl                       # native backend, default
pyrel run hello.pyl --backend=interp      # tree-walking interpreter
pyrel run hello.pyl --backend=vm          # bytecode VM
pyrel build hello.pyl -o hello            # keep the executable
pyrel emit hello.pyl -o hello.s           # read the generated assembly
pyrel asm hello.s -o hello.exe            # assemble and link by hand
pyrel ir hello.pyl                        # see which functions took the IR path
pyrel test tests/*.pyl                    # check every file on all backends
```

`pyrel test` runs each program on more than one backend and compares the
result. The interpreter is the correctness oracle; the native path is the one
that gets to be fast.

`pyrelm` is the package manager for migration work. It fetches PyPI artifacts,
unpacks them under `./pyrel_packages`, and records them in a manifest:

```sh
pyrelm install six --no-deps
pyrelm list
pyrelm path six
```

PyPI ships Python source, so this downloads code for porting; it does not make
Pyrel import Python wheels. See `docs/pyrelm.md` for the commands and safety
limits.

`pyrel-gpu` emits GPU kernels as generated C-family source: CUDA C++ for
NVIDIA and Metal Shading Language for Apple GPUs. A kernel uses `thread_id()`
for the per-thread index and compiles through `nvcc` or Xcode on the target
machine. See `docs/gpu.md`.

There is also `pyrel repl`, `pyrel check` (static warnings) and `pyrel fmt`
(consistent indentation). `pyrel check` catches unreachable code,
self-assignment, constant conditions and division by a literal zero. Parse
errors print the file, line, column and a caret under the offending token.
Runtime errors print the file and position plus a stack of active Pyrel
function frames; the interpreter and VM track exact statement positions, and
native executables report the source file directly without going through the
C runtime's stdio streams. There are no exceptions: `ok`, `err`, `is_ok`,
`is_err`, `unwrap` and `unwrap_err` give you failures as ordinary values you
can branch on.

## What the language looks like

```python
def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)

class Point:
    def __init__(self, x, y):
        self.x = x
        self.y = y
    def length(self):
        return sqrt(self.x * self.x + self.y * self.y)

from math import sqrt

xs = [3, 1, 2]
print(xs.where(lambda v: v > 1).select(lambda v: v * 10))
print(fib(32))
print(Point(3.0, 4.0).length())
```

You get indentation-based blocks, `#` comments, `int`, `float`, `str`, `bool`,
`None`, lists, dicts, classes with methods, first-class functions, recursion,
lambdas, slicing, `for ... in`, `while`, `break`, `continue`, imports and a
working standard library. `map`, `filter`, `reduce`, `sorted`, `enumerate`,
`zip`, regex, CSV, JSON, file I/O, OS helpers and a small HTTP client are all
there. `stdlib/` ships `strings.pyl`, `lists.pyl`, `stats.pyl` and
`tensrflow.pyl`, a teaching-scale tensor library. Set `PYREL_PATH` to add more
module directories.

Composite data has syntax over that object model: `struct Name:` followed by
one field name per line generates a class with a positional constructor, and
`enum Name:` followed by variant names generates a tagged value with a
constructor `Name(tag, value)`, a checked `tag` and a `has(tag)` method. Lists
are the dynamic arrays and dicts are the hash maps; both already work on all
three backends. `tests/composites.pyl` exercises all four.

Java-shaped sugar is available too: `null`, `true` and `false` are aliases for
the existing values, `this` is an alias for `self` in methods, `new Class(...)`
is a constructor call, and `public`, `private`, `final` and `static` are accepted
before `class`, `struct`, `enum` and `def` with no runtime effect. They are
syntax conveniences, not a type system; `tests/java_sugar.pyl` covers them.
Control flow has the same flavor: `for (i = 0; i < n; i++):` is rewritten to an
initial assignment plus a `while` loop, and `i++` / `i--` become compound
assignments. No new opcode is involved, so both work on every backend;
`tests/java_control.pyl` covers them.

Python files are easier to bring over: type hints on parameters and variables
are ignored, `->` return hints are ignored, tuple unpacking, chained
comparisons, `not in`, `bool()`, `//=`, `%=`, `**=` and `a if c else b` are
accepted. The ternary form rewrites to `select(c, a, b)`, which evaluates both
values eagerly, so branch side effects are a migration caveat. See
`tests/python_compat.pyl`.

Ruby-shaped aliases are accepted as well: `nil`, `puts`, `elsif`, `unless`,
`until`, `require "module"`, `&&`, `||`, `!`, `end` as a no-op terminator, and a
list `each` method. They map onto the same AST nodes, so all three backends
handle them. Colonless blocks (`if x`, `def f(x)`, `class A`), symbols, `%w[...]` arrays,
`1..4` and `1...4` ranges, Ruby hash labels, bare `puts "text"` and `||=` are
also accepted. See `tests/ruby_full.pyl`. The interpreter also now has integer
fast paths for `//` and `**`, including floor semantics for negative operands.

Strings are UTF-8, not ASCII byte arrays. `utf8_len`, `utf8_at` and
`utf8_slice` count code points; `utf8_valid` checks a sequence;
`utf8_byte_len` counts raw bytes; `ord` and `chr` convert single code points;
and `utf8_from_bytes` builds text from raw bytes. Malformed UTF-8 is reported
by name rather than replaced or left to crash the host.

There is also a small C FFI. `ffi_libc()` opens the platform C runtime,
`ffi_open(path)` opens a shared library by name, `ffi_sym(library, name)`
resolves a symbol, and `ffi_call` / `ffi_call64` invoke it with up to six
integer, boolean or string arguments. Strings are passed as pointers to their
UTF-8 bytes; `ffi_call` sign-extends a 32-bit integer result and `ffi_call64`
returns the raw 64-bit register. Pyrel checks its side of the call — arity,
argument types and symbol names — and reports failures by name. A C function
whose real prototype disagrees with the arguments is still a C function, so
the FFI is an explicit escape hatch rather than a safe wrapper.

The Python resemblance stops at a few places worth knowing before you write a
lot of code. A class may name up to eight bases and lookup walks them left to
right. Tuple unpacking, chained comparisons, `not in`, `bool()`, the ternary
form and `//=`, `%=` and `**=` are accepted as migration sugar. Ranges are not
subscriptable. Dicts are not iterable and come back in hash order. User
functions are arity-checked on all three backends. Integers hold 60 bits of
payload, floats print with `%g` (six significant digits), and `hex` formats the
unsigned 64-bit value. See `docs/language.md` for the full list.

## Three backends, one front end

| backend | what it does |
| --- | --- |
| `interp` | tree-walking interpreter, the reference implementation |
| `vm` | bytecode VM, faster than the interpreter, still fully dynamic |
| `native` (default) | lowers eligible integer functions to SSA IR, emits Intel-syntax x86-64, assembles and links in-process |

Eligible functions go through the pipeline described in `docs/ir.md`: AST to
SSA with block parameters, constant folding, dead-code elimination, leaf
inlining, linear-scan register allocation, then assembly. `pyrel ir <file.pyl>`
prints the IR so you can see which functions made it. Everything else — floats,
strings, lists, dynamic calls — stays on the boxed generic path. Every function
still gets a generic body, so a fast-path function that receives a non-integer
falls back instead of breaking.

Windows targets the Microsoft x64 calling convention with shadow space;
Linux and macOS use System V, with Mach-O symbol prefixes on macOS. macOS
output targets x86-64, so it runs natively on Intel Macs and through Rosetta 2
on Apple Silicon. That path was developed on Windows and is not verified here.

Plain HTTP uses native sockets. HTTPS is handed to the system `curl`.

## Memory

Runtime objects come from one contiguous address-space reservation, not from
`malloc` per object. The runtime reserves 8 GiB of address space (falling back
to 64 MiB if that fails) and commits real pages in 64 KiB blocks only as the
bump pointer reaches them. Each thread claims a private 16 KiB bump window, so
the hot allocation path touches no atomics. Nothing is ever freed and there is
no garbage collector: no use-after-free, no double free, no collector pauses.

The cost is that memory grows monotonically and the process exit is the
deallocation. A long-running server that allocates per request will run out.
Pyrel is built for tools and scripts that start, work, and exit. Call frames are
separate — each thread gets a non-moving 2 MiB stack reservation committed in
64 KiB steps, which is why the 2000-call recursion limit is a clean error
instead of a crash.

Automatic safety is enforced at the boundaries: allocation counts are checked
for overflow before a buffer is sized, file reads verify their length, recursive
printing and JSON parsing have depth limits, empty separators are rejected,
format indexes are range-checked, and dictionary deletion on an empty table is
a no-op. HTTPS arguments are restricted before being handed to `curl`, HTTP
chunk sizes are bounded by the response length, and regex patterns are capped.
Malformed input produces a named Pyrel error rather than a host crash;
`tests/memory_safety_test.py` exercises the refusal paths.

The full design is on the site under Memory model (`site/content_systems.py`).

## Speed, honestly

On this machine `pyrel build bench/fib.pyl` takes about 21 ms end to end;
`gcc -O2` on the equivalent C takes about 382 ms. Pyrel starts in about 12.7 ms
where Java 21 takes about 110.5 ms. The integer fast path is why recursive
integer code runs in the same ballpark as C.

Java wins the loop, string and tail-latency benchmarks here. Pyrel wins the
sort benchmark and startup. A memoised recursive benchmark is not a fair fight
against an unmemoised C one, and the performance chapter says so. Numbers,
including the unflattering ones, are in `site/content_ref.py` behind the
Performance page.

## Layout

```
src/
  regions.c     one reservation, lazy commit, per-thread bump windows
  runtime.c     tagged values, builtins, modules, checked arithmetic
  lexer.c       indentation-aware tokenizer
  parser.c      recursive descent + Pratt expression parser
  resolver.c    local slot resolution
  interp.c      reference interpreter
  vm.c          bytecode VM
  irgen.c       AST to SSA lowering
  iremit.c      IR to x86-64 assembly
  ira.c         linear-scan register allocation
  codegen.c     assembly emitter and generic fallback bodies
  pyasm.c       assembler
  pylink.c      PE32+ linker
  parallel.c    persistent worker pool
  driver.c      pipeline
  main.c        CLI
tests/          programs with assertions
examples/       sample programs
stdlib/         reusable Pyrel modules
docs/           language, IR and memory references
site/           generated documentation site
```

## Limits

This is a working end-to-end toolchain, not a production language. There are
no static types, borrow checking or formal proofs. Values outside the integer
fast path are boxed and dynamically dispatched, so dynamic workloads are slower
than C++. Only x86-64 native codegen exists, there are no exceptions or
generics, and the language is not self-hosting. Those limits are deliberate:
the point was to build the whole chain and understand every layer of it.

## License

Licensed under the [GNU General Public License v3.0](LICENSE).
