# The Pyrel language

Pyrel is meant to feel familiar if you have written Python. Indentation decides
where a block begins and ends, `#` starts a comment, and the usual `def`,
`class`, `if`, `while` and `for` keywords are there. It is a smaller language
than Python, though, and a few of the differences will bite you if you assume
otherwise. They are listed at the end. Start here for the parts that work.

## Values

| type | examples |
| --- | --- |
| `int` | `1`, `-42`, `2 ** 10`, `7 // 2` |
| `float` | `1.5`, `.5`, `1e3`, `2.5e-3`, `9 / 3` |
| `str` | `"hello"`, `'world'`, `"a" + "b"`, `"ab" * 3` |
| `bool` | `True`, `False` |
| `None` | `None` |
| `list` | `[1, 2, 3]`, `xs[1:4]`, `xs + [4]` |
| `dict` | `{"a": 1, "b": 2}`, `d["a"]`, `d["c"] = 3` |
| function | `def` functions and `lambda` |
| class / instance | `class Point: ...`, `Point(1, 2)` |
| module | `import math as m` |

`False`, `None`, `0`, `""` and `[]` are falsy. Integers carry a 60-bit payload;
floats print with `%g`, which is six significant digits. `hex(n)` prints the
unsigned 64-bit form, so `hex(-1)` is `0xffffffffffffffff`.

## Statements

```python
x = 1
x += 2
print(x)

def add(a, b):
    return a + b

class Counter:
    def __init__(self, start):
        self.value = start
    def tick(self):
        self.value += 1
        return self.value

if x > 0:
    print("positive")
elif x == 0:
    print("zero")
else:
    print("negative")

i = 0
while i < 3:
    i += 1
    if i == 2:
        continue
    print(i)

for item in [1, 2, 3]:
    print(item)
```

`break`, `continue`, `return` and `pass` all work. Lists support indexed
assignment, including nested indexes: `xs[0] = 9` and `matrix[i][j] = value`.

## Expressions

From loosest to tightest:

| precedence | operators |
| --- | --- |
| 1 | `or` |
| 2 | `and` |
| 3 | `==`, `!=`, `<`, `<=`, `>`, `>=`, `in` |
| 4 | `+`, `-` |
| 5 | `*`, `/`, `%`, `//` |
| 6 | `**` |
| unary | `not`, `-` |
| postfix | calls, indexing, slicing, attributes |

## Functions and classes

```python
f = lambda x: x * 2
print(f(21))

def apply(fn, xs):
    out = []
    for x in xs:
        out.append(fn(x))
    return out
```

Functions are first-class and recursive. Classes give you methods, `self` and
attribute assignment. A class may name one base class in parentheses; lookup
walks that chain. Lambdas are first-class too,
but they do not capture enclosing function locals: a free name resolves to a
global, not to the local of the function that created the lambda.

## Coming from Python

Pyrel accepts several Python forms as syntax sugar so existing code needs fewer
edits:

- `def f(x: int, y: str = "a") -> int:` — annotations and defaults are ignored.
- `x: int = 1` — a variable annotation is ignored, leaving the assignment.
- `a, b = values` — rewritten to two indexed assignments.
- `a < b < c` — rewritten to `(a < b) and (b < c)`.
- `x not in xs` — rewritten to `not (x in xs)`.
- `bool(value)`, and the compound operators `//=`, `%=` and `**=`.
- `a if cond else b` — rewritten to `select(cond, a, b)`.

`select` is an ordinary builtin, so both branches are evaluated before it
chooses. If a branch has side effects, rewrite the expression by hand.

## Coming from Ruby

Ruby-shaped aliases are sugar over existing nodes: `nil` is `None`, `puts` is
`print`, `elsif` is `elif`, `&&` and `||` are `and` and `or`, and `!` is `not`.
`unless cond:` becomes `if not cond:`; `until cond:` becomes `while not cond:`.
`require "name"` imports that module, and `end` is accepted as a no-op line so
Ruby-style terminators do not break an indented file. Lists have an `each`
method that calls a one-argument function for every item.

A block may omit the colon: `if x`, `def f(x)` and `class A` followed by an
indented body and `end` all parse. Symbols (`:name`) become strings, `%w[a b]`
becomes a list of strings, `1..4` and `1...4` become half-open ranges, hash
labels (`{a: 1}`) become string keys, and `puts "text"` works without
parentheses. `||=` assigns only when the current value is falsy.

Indentation still delimits blocks. Ruby's literal block syntax (`do |x| ... end`
attached to a call), string interpolation, `attr_accessor`, begin/rescue and
gems are not part of this layer.

## Structs and enums

```python
struct Point:
    x
    y

p = Point(3, 4)
p.x = 9
print(p.x)

enum Outcome:
    Ok
    Err

r = Outcome("Ok", 42)
print(r.has("Ok"))
print(r.has("Err"))
print(r.value)
```

A `struct` lists fields once; the parser generates a class with an `__init__`
that assigns each field from a same-named argument. An `enum` declares tag
names; the generated constructor takes a tag and a payload, asserts the tag is
one of the declared names, and stores it in `tag` with the payload in `value`.
`has(tag)` checks the tag. Both are syntax over the existing class model, so
they behave the same on the interpreter, VM and native backends.

## Java-shaped sugar

```python
class Person:
    def __init__(this, name):
        this.name = name

public final class Box:
    def __init__(this, value):
        this.value = value

p = new Person("Ada")
print(p.name)
print(null)
print(true, false)
```

`null`, `true` and `false` are aliases for `None`, `True` and `False`. `this`
is rewritten to `self` by the lexer, so it works as a parameter name and inside
method bodies. `new` before a call is ignored, so `new Box(7)` is the same as
`Box(7)`. `public`, `private`, `final` and `static` may precede a class, struct,
enum or function declaration and carry no runtime meaning. There is no access
control, static storage or type checking behind them.

C-style loops are accepted as sugar:

```python
total = 0
for (i = 0; i < 5; i++):
    total += i
```

The parser rewrites that into an initial assignment followed by a `while` loop
with the step statement appended to the body. Postfix `++` and `--` become
`+= 1` and `-= 1` on the target. Both forms work on all three backends.

## Collections

```python
xs = [3, 1, 2]
print(sorted(xs))
print(xs.where(lambda x: x > 1))
print(xs.select(lambda x: x * 2))
print(enumerate(["a", "b"]))
print(zip([1, 2], [3, 4]))
print(format("{0} + {1} = {2}", 1, 2, 3))
```

List methods: `append`, `pop`, `clear`, `reverse`, `where`, `select`,
`orderby`, `first`, `last`, `count`, `any`, `all`. String methods: `upper`,
`lower`, `strip`, `join`, `split`. `map`, `filter` and `reduce` are available as
builtins. Dictionaries have `keys`, `values`, `get` and `delete`, and `key in d`
tests membership.

## Modules and the standard library

```python
import math
import math as m
from math import sqrt

print(math.pi)
print(m.floor(2.9))
print(sqrt(81.0))
```

Built-in modules are `math`, `sys` and `time`. `sys.argv` is the list of
command-line arguments. File helpers are `read_file`, `write_file`,
`append_file` and `file_exists`. `json_parse(text)` and `json_stringify(value)`
handle JSON natively; JSON objects become dicts, arrays become lists and
`null` becomes `None`. OS helpers include `os_cwd`, `os_chdir`, `os_getenv`,
`os_system`, `os_list_dir`, `os_remove` and `os_sleep`.

`stdlib/tensrflow.pyl` is a small numeric library written in Pyrel:

```python
import tensrflow as tf
seed(9)
A = [[1.0, 2.0], [3.0, 4.0]]
print(tf.matmul(A, A))
X = [[1.0], [2.0], [3.0], [4.0]]
y = [3.0, 5.0, 7.0, 9.0]
model = tf.train(X, y, 300, 0.05)
```

It provides `zeros`, `shape`, `rand_matrix`, `add`, `sub`, `scale`, `matmul`,
`transpose`, `dot`, `flatten`, `sigmoid`, `relu`, `mse`, `predict` and `train`.
It is a learning example, not a replacement for TensorFlow. `stdlib/` also
ships `strings.pyl`, `lists.pyl` and `stats.pyl`.

Source modules are `.pyl` files found in the current directory, in `stdlib/`
beside the compiler, and in directories listed in `PYREL_PATH`.

The native integer fast path is registered at startup. Everything else is a
`.pyl` file on that search path.

## HTTP

```python
r = http_request("GET", "https://example.com", None, [])
print(r[0], len(r[1]))
print(http_get("https://example.com"))
```

Plain HTTP uses native sockets. HTTPS goes through the system `curl`.

## Command line

```
pyrel run file.pyl [--backend=interp|vm|native]
pyrel build file.pyl [-o output]
pyrel emit file.pyl [-o output.s]
pyrel asm file.s [-o output.obj|output.exe]
pyrel test file.pyl [more.pyl ...]
pyrel repl
pyrel check file.pyl
pyrel ir file.pyl
pyrel fmt file.pyl [-o output]
```

`run` defaults to the native backend. `check` warns about unreachable
statements, self-assignment, constant conditions and division by a literal
zero. Parse errors print the file, line, column and a caret under the token.
Runtime errors print the source position and the active function frames.
`ok(value)`, `err(value)`, `is_ok`, `is_err`, `unwrap` and `unwrap_err` let a
program handle failure as a value instead of stopping at the fault.

Other builtins worth knowing: `regex_match`, `regex_find`, `csv_parse`,
`csv_stringify`, `hash`, `crc32`, `hex`, `gcd`, `lcm`, `clamp`, `lerp`,
`degrees`, `radians`, `hypot`, `sign`, and `http_server(port, handler)`.

UTF-8 strings get their own set: `utf8_valid`, `utf8_len`, `utf8_byte_len`,
`utf8_at`, `utf8_slice`, `utf8_from_bytes`, `ord` and `chr`. Ordinary string
indexing and `len` count bytes; the `utf8_*` names decode code points explicitly
and reject malformed sequences with a named error.

The C FFI is another small builtin family: `ffi_open(path)`, `ffi_libc()`,
`ffi_sym(library, name)`, `ffi_call(function, args)` and
`ffi_call64(function, args)`. Calls take at most six arguments, each an integer,
boolean or string. Strings are passed as pointers to their UTF-8 bytes.
`ffi_call` sign-extends a 32-bit result; `ffi_call64` returns the raw 64-bit
value for pointers and `size_t`. Pyrel validates arity, types and symbol names
before the call. A mismatched C prototype is outside that check, so the FFI is
deliberately narrow.

## Where this is not Python

These are the differences people hit most often:

- A class may name up to eight bases. Lookup walks them left to right, depth first.
- No ternary operator and no chained comparisons — write `a < b and b < c`.
- No `not in`; use `not (x in xs)`.
- No `bool()` builtin.
- Compound assignment exists for `+=`, `-=`, `*=` and `/=`, but not `//=`,
  `%=` or `**=`.
- `range` exists, but you cannot subscript it directly.
- Dicts are not iterable, and their order follows the hash table, not insertion.
- User functions are arity-checked on every backend. Passing the wrong number
  of arguments is a named error showing the function, expected count and given count.
- Integers hold 60 bits of payload, not arbitrary precision.
- Floats print as `%g` (six significant digits).
- `hex` formats the unsigned 64-bit value, including for negative inputs.

Runtime values live in one reserved region with lazy page commits and no
collector. Nothing is freed while the program runs, so memory grows until the
process exits. That is a good trade for a script and a bad one for a daemon.
