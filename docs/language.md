# Pyrel reference

## Values

| type | examples |
| --- | --- |
| int | `1`, `-42`, `2 ** 10`, `7 // 2` |
| float | `1.5`, `.5`, `1e3`, `2.5e-3`, `9 / 3` |
| str | `"hello"`, `'world'`, `"a" + "b"`, `"ab" * 3` |
| bool | `True`, `False` |
| None | `None` |
| list | `[1, 2, 3]`, `xs[1:4]`, `xs + [4]` |
| function | `def`, `lambda` |
| class / instance | `class Point: ...`, `Point(1, 2)` |
| dict | `{"a": 1, "b": 2}`, `d["a"]`, `d["c"] = 3` |
| module | `import math as m` |

Falsy values: `False`, `None`, `0`, `""`, `[]`.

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

`break`, `continue`, `return` and `pass` are supported. Lists support indexed
assignment: `xs[0] = 9` and `matrix[i][j] = value`.

## Expressions

Operators, from loosest to tightest:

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

## Functions

```python
f = lambda x: x * 2
print(f(21))

def apply(fn, xs):
    out = []
    for x in xs:
        out.append(fn(x))
    return out
```

Lambdas are first-class but do not capture enclosing function locals; free
names resolve to globals.

## Collections and functional tools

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
`orderby`, `first`, `last`, `count`, `any`, `all`.

String methods: `upper`, `lower`, `strip`, `join`, `split`.

## Modules

```python
import math
import math as m
from math import sqrt

print(math.pi)
print(m.floor(2.9))
print(sqrt(81.0))
```

Built-in modules: `math`, `sys`, `time`. `sys.argv` is a list of command-line
arguments. File helpers: `read_file`, `write_file`, `append_file`, `file_exists`.

Dictionaries: `keys`, `values`, `get`, `delete`, and `key in dict`.

JSON is handled natively by `json_parse(text)` and `json_stringify(value)`.
JSON objects become k dictionaries, arrays become lists, `null` becomes `None`.

OS helpers: `os_cwd`, `os_chdir`, `os_getenv`, `os_system`, `os_list_dir`,
`os_remove`, `os_sleep`.

### tensrFlow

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
This is a compact learning example, not a replacement for TensorFlow.

Runtime values live in a fixed static bump region. There is no per-object heap
allocation, no freeing of live objects and no garbage collector, so object
references cannot dangle. Memory use grows monotonically up to the region size.

Source modules are `.pyl` files found in:

1. the current directory,
2. `stdlib/` beside the compiler,
3. directories in `PYREL_PATH`.

The `stdlib/` directory ships `strings.pyl`, `lists.pyl` and `stats.pyl`.

## HTTP

```python
r = http_request("GET", "https://example.com", None, [])
print(r[0], len(r[1]))
print(http_get("https://example.com"))
```

Plain HTTP uses native sockets; HTTPS is delegated to the system `curl`.

## Command line

```
pyrel run file.pyl [--backend=interp|native]
pyrel build file.pyl [-o output]
pyrel emit file.pyl [-o output.s]
pyrel test file.pyl [more.pyl ...]
pyrel repl
pyrel check file.pyl
pyrel fmt file.pyl [-o output]
```

`pyrel check` warns about unreachable statements, self-assignment, constant
conditions and division by literal zero. `pyrel fmt` reprints a parsed program with
consistent indentation.

Additional builtins: `regex_match`, `regex_find`, `csv_parse`, `csv_stringify`,
`hash`, `crc32`, `hex`, `gcd`, `lcm`, `clamp`, `lerp`, `degrees`, `radians`,
`hypot`, `sign`, and `http_server(port, handler)`.
