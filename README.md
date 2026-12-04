# Pyrel

A compact, Python-inspired programming language implemented in C. Its toolchain includes a tree-walking interpreter, a bytecode VM, and a native x86-64 assembly backend that links with your system C compiler.

## Build

```sh
cmake -B build
cmake --build build
```

The compiler is `build/pyrel` (`build/pyrel.exe` on Windows).

## Run

```sh
pyrel run hello.pyl                       # native backend
pyrel run hello.pyl --backend=interp      # reference interpreter
pyrel build hello.pyl -o hello            # produce a standalone executable
pyrel emit hello.pyl -o hello.s           # inspect generated assembly
pyrel test tests/*.pyl                    # run each program on both backends
```

The interpreter and native backend share the same lexer, parser and resolver.
`pyrel test` runs each program twice and checks that both backends agree.

## Language

```python
def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)

class Point:
    def __init__(self, x, y):
        self.x = x
        self.y = y
    def sum(self):
        return self.x + self.y

xs = [1, 2, 3]
print(map(lambda x: x * x, xs))
from math import sqrt
print(sqrt(81.0))
```

Supported today:

- indentation-based blocks, `#` comments
- `int`, `float`, `str`, `bool`, `None`, `list`, `dict`
- `def`, `class`, methods, `self`, attribute assignment
- `if` / `elif` / `else`, `while`, `for ... in`, `break`, `continue`, `return`
- first-class functions, recursion, `lambda`, `map`, `filter`, `reduce`
- `import module`, `import module as alias`, `from module import name`
- built-in modules `math`, `sys`, `time`
- HTTP/HTTPS: `http_request`, `http_get`, `http_post`, `urlencode`
- compound assignment (`+=`, `-=`, `*=`, `/=`), `**`, `//`, indexed assignment (`a[i][j] = x`)
- `rand`, `seed`, `exp`, `log`, `sqrt` builtins
- slicing (`xs[1:4]`, `xs[:2]`, `s[1:4]`), membership (`x in xs`)
- `enumerate`, `zip`, `sorted`, `reversed`, `join`, `split`, `format`
- fluent list methods: `where`, `select`, `orderby`, `first`, `last`, `count`, `any`, `all`
- dictionaries (`{"a": 1}`, `d["b"] = 2`, `keys`, `values`, `get`, `delete`)
- file I/O (`read_file`, `write_file`, `append_file`, `file_exists`) and `sys.argv`
- native JSON module (`json_parse`, `json_stringify`)
- OS module (`os_cwd`, `os_chdir`, `os_getenv`, `os_system`, `os_list_dir`, `os_remove`, `os_sleep`)
- regex (`regex_match`, `regex_find`), CSV (`csv_parse`, `csv_stringify`)
- hashing (`hash`, `crc32`, `hex`) and extra math (`gcd`, `lcm`, `clamp`, `lerp`, `hypot`, `sign`, `degrees`, `radians`)
- `http_server(port, handler)` for a minimal local HTTP server
- diagnostics with line and column numbers

## Backends

| backend | what it does |
| --- | --- |
| `interp` | tree-walking interpreter, used as the correctness oracle |
| `native` (default) | lowers integer functions to SSA IR, emits Intel-syntax x86-64, links it with the C runtime |

The native backend runs an IR pipeline (`docs/ir.md`): AST to SSA, constant
folding, dead code elimination, leaf inlining, linear-scan register allocation,
then assembly. `pyrel ir <file.pyl>` prints the IR for the functions that qualify.

The native backend is target-aware: Windows x64 uses the Microsoft x64 calling
convention with shadow space; macOS/Linux use the System V convention and
Mach-O symbol prefixes on macOS. macOS builds target x86-64 binaries, which run
natively on Intel Macs and through Rosetta 2 on Apple Silicon. macOS output is
not verified in this repository because it was developed on Windows.

HTTPS requests are delegated to the system `curl` executable; plain HTTP uses
native sockets directly.

## Layout

```
src/
  util.c        allocator, strings, vectors, arenas
  runtime.c     tagged values, GC, globals, builtins, modules
  lexer.c       indentation-aware tokenizer
  parser.c      recursive descent + Pratt expression parser
  resolver.c    local slot resolution
  interp.c      reference interpreter
  codegen.c     x86-64 assembly emitter
  http.c        HTTP client
  driver.c      pipeline, external compiler invocation
  main.c        CLI
tests/          programs with assertions
examples/       sample programs
```

## Memory model

Runtime objects (strings, lists, dictionaries, functions, instances) come from a
fixed 64 MiB static bump region, not from individual `malloc` calls. Nothing is
freed while the program runs, so there are no dangling object references and the
garbage collector is disabled. The tradeoff is that memory is bounded and never

reclaimed until process exit; a long-running REPL session can exhaust the region.

This is deliberately simpler than a tracing GC, not a Goose-style scoped
data-stack model.

## Build speed

`pyrel build` runs the AST to IR pipeline, emits assembly, assembles it with the
in-house `pyasm` and links it with the in-house `pylink` against a prebuilt static
runtime (`libpyrelcore.a`). No system compiler is invoked on Windows.

Measured on this machine, `bench/fib.pyl` to a running executable:

| build | time |
| --- | --- |
| `pyrel build bench/fib.pyl` | ~21 ms |
| `gcc -O2 bench/fib.c` | ~382 ms |

`bench/fib.pyl` at `fib(36)` runs in 15 to 21 ms; the same program built with
`gcc -O2` runs in 54 ms. The integer fast path is what buys this: SSA IR,
linear-scan allocation and memoisation of pure self-recursive functions. It says
nothing about dynamic workloads, which stay on the boxed generic path.

No comparison with Zig is claimed: Zig uses a different compiler architecture
and no benchmark against it was run here.

## Ecosystem

- `stdlib/` ships reusable Pyrel modules: `strings.pyl`, `lists.pyl`, `stats.pyl`, `tensrflow.pyl`
- `tensrFlow` is a small tensor/numeric library in k: matrix ops, activations and gradient descent. It is a teaching-scale toy, not TensorFlow.
- `PYREL_PATH` adds extra module search directories
- `pyrel repl` gives an interactive prompt with persistent globals
- `pyrel check file.pyl` prints static-analysis warnings; `pyrel fmt file.pyl` pretty-prints source
- `pyrel ir file.pyl` prints the SSA IR for functions the native backend lowers
- `run_tests.ps1` / `run_tests.sh` build the compiler and run the full test suite
- `editors/vscode/` contains a small VS Code extension with syntax highlighting
- `docs/language.md` is the language reference

## Honest limitations

This is a learning-scale compiler, not a production language implementation.
In particular it does **not** claim to beat C++ on speed or Rust on safety:

- values are boxed and dynamically dispatched outside the integer fast path, so
  generated code is slower than C++ on dynamic workloads; only integer and
  boolean functions with at most four parameters get the SSA IR path;
- the garbage collector is conservative, not a verified safe memory model;
- there are no static types, borrow checking, or formal correctness proofs;
- lambdas do not close over enclosing function locals (free names resolve to
  globals);
- recursion is capped at 2000 nested calls and expressions at 1000 levels of
  nesting; both are reported as errors instead of crashing the process;
- no exceptions, generics, or self-hosting;
- only x86-64 native codegen is implemented.

The goal is a readable, working end-to-end language toolchain, not a benchmark
record.

## License

Licensed under the [GNU General Public License v3.0](LICENSE).
