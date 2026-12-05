from build import page, landing, write, REPO

PAGES = {}
LANDING = {}


LANDING["index.html"] = """
<section class="hero">
  <div class="eyebrow"><b>●</b> v1.0 · x86-64 · Windows, Linux, macOS</div>
  <h1>A small language that compiles<br><em>straight to machine code.</em></h1>
  <p class="big">Pyrel reads like Python and ships like a systems language. The compiler
  emits x86-64 itself, assembles it with its own assembler, links it with its own linker,
  and hands you an executable. No gcc in the loop. No JIT. No garbage collector.</p>
  <div class="cta">
    <a class="btn primary" href="getting-started.html">Get started</a>
    <a class="btn ghost" href="tour.html">Read the tour</a>
  </div>
  <p class="meta">Every value lives in one arena. Every build is a few milliseconds.</p>
</section>

<section class="facts">
  <div class="fact"><div class="n">21 ms</div><div class="k">fib.pyl → running executable</div></div>
  <div class="fact"><div class="n">12.7 ms</div><div class="k">process start to first output</div></div>
  <div class="fact"><div class="n">1 MB</div><div class="k">private memory at rest</div></div>
  <div class="fact"><div class="n">0</div><div class="k">collector pauses, ever</div></div>
</section>

<div class="split">
<pre><code>def fib(n):
    if n &lt; 2:
        return n
    return fib(n - 1) + fib(n - 2)

class Point:
    def __init__(self, x, y):
        self.x = x
        self.y = y
    def length(self):
        return sqrt(self.x * self.x + self.y * self.y)

xs = [3, 1, 2]
print(xs.where(lambda v: v &gt; 1).select(lambda v: v * 10))
print(fib(32))
print(Point(3.0, 4.0).length())</code></pre>
<div>
<h3 style="margin-top:0">What it is</h3>
<p style="color:var(--ink-soft)">A complete toolchain in about 20k lines of C: indentation
lexer, recursive-descent parser, slot resolver, three backends, an assembler, a linker,
and a runtime that never frees.</p>
<p style="color:var(--ink-soft)">The interpreter is the oracle. The bytecode VM is the
middle road. The native backend lowers eligible integer functions through an SSA IR,
runs constant folding, dead-code elimination and linear-scan register allocation, then
writes Intel-syntax assembly — assembled in-process, linked in-process.</p>
<p style="color:var(--ink-soft)">Parse errors tell you the line and column. Runtime errors
say what broke without a source position. When something is slow, there is a chapter
explaining why.</p>
</div>
</div>

<section class="cards">
  <a class="card" href="getting-started.html">
    <h3>Getting started</h3>
    <p>Build the compiler in two commands, run your first program, and see what each of the three backends does.</p>
  </a>
  <a class="card" href="tour.html">
    <h3>Language tour</h3>
    <p>Values, operators, control flow, slicing — everything the parser accepts, with the edge cases named.</p>
  </a>
  <a class="card" href="native.html">
    <h3>Native backend</h3>
    <p>How a function becomes machine code: SSA, register allocation, and the calling convention it targets.</p>
  </a>
  <a class="card" href="memory.html">
    <h3>Memory model</h3>
    <p>One reservation, lazy commit, per-thread bump windows. Why there is no collector and what that buys.</p>
  </a>
  <a class="card" href="builtins.html">
    <h3>Function reference</h3>
    <p>Every builtin and module function, searchable, with the argument checks each one performs.</p>
  </a>
  <a class="card" href="performance.html">
    <h3>Performance</h3>
    <p>Measured against C and Java on the same workloads, including the numbers that do not flatter Pyrel.</p>
  </a>
</section>

<section class="closing">
  <div class="box">
    <div>
      <h2>Read the whole thing, or just copy the binary.</h2>
      <p>The compiler is one static executable. Build it, put it on your PATH, and every
      <code>.pyl</code> file becomes a native program.</p>
    </div>
    <a class="btn primary" href="getting-started.html">Build Pyrel</a>
  </div>
</section>
"""


PAGES["getting-started.html"] = page(
    "Getting started",
    """
<p>Pyrel has no dependencies beyond a C11 compiler to build the compiler itself. Once
<code>pyrel</code> exists, it produces executables on its own: the assembler and linker
ship inside it.</p>

<h2>Build the compiler</h2>

<pre><code>cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 8</code></pre>

<p>On Linux or macOS drop the generator flag and use <code>cmake -S . -B build</code>.
The result is <code>build/pyrel</code> (<code>build/pyrel.exe</code> on Windows), a single
static binary of roughly 390 KB. If you would rather not use CMake, <code>build.sh</code>
and <code>build.bat</code> compile the same source set with <code>cc -O2 -Wall -Wextra</code>.</p>

<h2>Your first program</h2>

<pre><code>n = 0
total = 0
while n &lt; 10:
    total += n
    n += 1
print("sum is " + str(total))</code></pre>

<pre><code>pyrel run hello.pyl</code></pre>

<p><code>run</code> defaults to the native backend. It compiles the file, writes a
temporary executable next to the source, runs it, and deletes it. If you want to keep
the binary, use <code>build</code>:</p>

<pre><code>pyrel build hello.pyl -o hello
./hello</code></pre>

<h2>Pick a backend</h2>

<p>All three backends share the lexer, parser and resolver, so they accept exactly the
same programs. They differ only in how they execute them.</p>

<table>
<thead><tr><th>backend</th><th>flag</th><th>what it does</th></tr></thead>
<tbody>
<tr><td><code>native</code></td><td>default</td><td>SSA IR → x86-64 → in-house assembler and linker. Fastest, and the one <code>build</code> uses.</td></tr>
<tr><td><code>vm</code></td><td><code>--backend=vm</code></td><td>Stack bytecode with a compact dispatch loop. No codegen, so no warm-up.</td></tr>
<tr><td><code>interp</code></td><td><code>--backend=interp</code></td><td>Tree walker. Slowest, simplest, and the correctness oracle for the other two.</td></tr>
</tbody>
</table>

<p>Because the interpreter is the reference, <code>pyrel test</code> can run a program on
both backends and compare the transcript. A disagreement is a compiler bug, not a user
error, and the test harness treats it that way.</p>

<pre><code>pyrel test tests/*.pyl</code></pre>

<h2>Look at the machine code</h2>

<p>You can stop the pipeline at any point. <code>emit</code> prints the assembly the
native backend produced; <code>asm</code> takes that assembly and produces an object file
or an executable on its own.</p>

<pre><code>pyrel emit fib.pyl -o fib.s
pyrel asm fib.s -o fib.exe</code></pre>

<p><code>pyrel ir fib.pyl</code> prints the intermediate representation for the functions
that qualified for the fast path. That is the most useful tool in the box when a function
is slower than you expected — if it is not in the IR dump, it never got the fast path.</p>

<h2>Where files go</h2>

<pre><code>src/        compiler and runtime
stdlib/     reusable Pyrel modules
examples/   sample programs
tests/      assertion suites
bench/      benchmarks and harness scripts
site/       this website
docs/       long-form notes</code></pre>

<h2>Add it to your PATH</h2>

<pre><code>cmake --install build --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
export PYREL_HOME="$HOME/.local"</code></pre>

<p><code>PYREL_HOME</code> tells the compiler where the installed <code>stdlib</code> lives.
<code>PYREL_PATH</code> adds extra module search directories. Neither is needed when you
run the compiler out of a source checkout — it finds <code>stdlib/</code> next to itself.</p>

<div class="note"><strong>Windows note.</strong> The compiler links <code>ws2_32</code> for
sockets. Everything else is CRT-only, and the produced executables depend on
<code>ucrtbase</code> and <code>kernel32</code>, nothing more.</div>
""",
    lede="Two commands to a working compiler, and three ways to run the same program.",
    desc="Build the Pyrel compiler and run your first program on the native, VM and interpreter backends.",
)


PAGES["tour.html"] = page(
    "Language tour",
    """
<p>Pyrel is deliberately small. This page covers every construct the parser accepts.
If something is not here, it does not exist — there are no hidden forms, no grammar
extensions, no macros.</p>

<h2>Values and types</h2>

<table>
<thead><tr><th>type</th><th>written as</th><th>notes</th></tr></thead>
<tbody>
<tr><td><code>int</code></td><td><code>1</code>, <code>-42</code>, <code>0xFF</code></td><td>61-bit signed, tagged. Operations that overflow promote to float.</td></tr>
<tr><td><code>float</code></td><td><code>1.5</code>, <code>.5</code>, <code>1e3</code></td><td>IEEE double, boxed.</td></tr>
<tr><td><code>str</code></td><td><code>"hi"</code>, <code>'hi'</code></td><td>Immutable, byte-oriented, UTF-8 passthrough.</td></tr>
<tr><td><code>bool</code></td><td><code>True</code>, <code>False</code></td><td>Tagged like integers, distinct type name.</td></tr>
<tr><td><code>None</code></td><td><code>None</code></td><td>One singleton.</td></tr>
<tr><td><code>list</code></td><td><code>[1, 2, 3]</code></td><td>Growable, mixed types allowed.</td></tr>
<tr><td><code>dict</code></td><td><code>{"a": 1}</code></td><td>Insertion-ordered, string or int keys.</td></tr>
<tr><td>function</td><td><code>def</code>, <code>lambda</code></td><td>First class.</td></tr>
<tr><td>class / instance</td><td><code>class P: ...</code></td><td>Single inheritance chain, no metaclasses.</td></tr>
<tr><td>module</td><td><code>import math</code></td><td>Attribute bag.</td></tr>
</tbody>
</table>

<p>Truthiness is the usual set: <code>False</code>, <code>None</code>, <code>0</code>,
<code>0.0</code>, <code>""</code>, <code>[]</code> and <code>{}</code> are falsy.
Everything else is truthy.</p>

<h2>Variables</h2>

<p>Assignment creates a binding. There is no declaration keyword and no block scoping:
a name assigned inside an <code>if</code> is visible after it, because blocks do not open
a new scope. Functions do.</p>

<pre><code>x = 1
x += 2
x *= 10
print(x)</code></pre>

<p>Compound assignment exists for <code>+= -= *= /=</code> and nothing else — there is no
<code>//=</code>, no <code>%=</code> and no <code>++</code>. Write the long form for those.
Names must be assigned before they are read; the resolver catches the common case at compile
time and the runtime catches the rest.</p>

<h2>Control flow</h2>

<pre><code>if score &gt; 90:
    grade = "A"
elif score &gt; 80:
    grade = "B"
else:
    grade = "C"

while running:
    step += 1
    if step &gt; 100:
        break

for item in [1, 2, 3]:
    if item == 2:
        continue
    print(item)</code></pre>

<p>Blocks are indentation, exactly like Python: a colon, a newline, and a deeper indent.
Tabs and spaces are both accepted but must not be mixed inside one block — the lexer
reports the line if they are.</p>

<p><code>for ... in</code> iterates lists, strings and ranges. Dictionaries are not
iterable; take <code>keys(d)</code> and loop over that. <code>break</code> and
<code>continue</code> behave as you would expect. There is no <code>else</code> clause on
loops, and the loop target is one name — no tuple unpacking.</p>

<h2>Operators</h2>

<table>
<thead><tr><th>binding</th><th>operators</th></tr></thead>
<tbody>
<tr><td>loosest</td><td><code>or</code></td></tr>
<tr><td></td><td><code>and</code></td></tr>
<tr><td></td><td><code>==  !=  &lt;  &lt;=  &gt;  &gt;=  in</code></td></tr>
<tr><td></td><td><code>+  -</code></td></tr>
<tr><td></td><td><code>*  /  %  //</code></td></tr>
<tr><td></td><td><code>**</code> (right associative)</td></tr>
<tr><td></td><td><code>not</code>, unary <code>-</code></td></tr>
<tr><td>tightest</td><td>calls, indexing, slicing, attribute access</td></tr>
</tbody>
</table>

<p><code>and</code> and <code>or</code> short-circuit and return the deciding operand,
not a boolean — so <code>x or default</code> works. <code>in</code> tests list membership,
substring, or dictionary keys.</p>

<p>Division always produces a float; <code>//</code> floors and stays an integer.
Integer arithmetic promotes to float on overflow rather than wrapping. The tag leaves 60
bits of payload, so <code>2 ** 59</code> is still an integer and <code>2 ** 60</code> is
not:</p>

<pre><code>print(7 // 2)
print(7 / 2)
print(2 ** 59)
print(2 ** 60)</code></pre>

<pre><code>3
3.5
576460752303423488
1.15292e+18</code></pre>

<p>Floats print with six significant digits, which is why the last line is short. The value
itself is a full double; only the default rendering is compact.</p>
<h2>Strings</h2>

<pre><code>s = "hello"
print(s[1])
print(s[1:4])
print(s * 3)
print(len(s))
print("ell" in s)</code></pre>

<p>Slicing is <code>[start:stop]</code> with either bound optional, clamp-to-length
semantics, and negative indices counting from the end. Strings are bytes, so a slice can
split a multi-byte character — that is the caller's problem, not the runtime's.</p>

<h2>Comments and layout</h2>

<p>A <code>#</code> outside a string starts a comment that runs to the end of the line.
Blank lines and comment-only lines are ignored by the indentation logic, so you can space
out a block freely.</p>

<div class="note"><strong>Style.</strong> The compiler's own standard library is written
without comments. Names carry the intent; if a line needs a paragraph, the line is usually
wrong. Your code does not have to follow that, but the examples here do.</div>

<h2>What is not there</h2>

<ul>
<li>No <code>try</code>/<code>except</code>. Errors terminate the program with a message.</li>
<li>No <code>yield</code>, no generators, no coroutines.</li>
<li>No comprehensions.</li>
<li>No <code>global</code>/<code>nonlocal</code> keywords; assignment inside a function is always local.</li>
<li>No operator overloading.</li>
<li>No inheritance: a class list takes no base class.</li>
<li>No tuple unpacking, so <code>for a, b in pairs:</code> is a parse error. Index the pair instead.</li>
<li>No keyword arguments, no defaults, and no argument-count check on user functions.</li>
</ul>

<p>Each omission is a deliberate trade: less grammar, fewer cases for the resolver, fewer
surprises when reading someone else's file. The gaps that surprise people most — unpacking
and inheritance — have workarounds in <a href="collections.html">Collections</a> and
<a href="objects.html">Objects</a>.</p>
""",
    lede="Every construct in the grammar, and the cases where Pyrel deliberately differs from Python.",
    desc="Pyrel language tour: values, variables, control flow, operators, strings, slicing and the deliberate omissions.",
)


PAGES["functions.html"] = page(
    "Functions",
    """
<p>Functions are the unit of reuse and the unit of compilation. The native backend decides
per function whether it can take the integer fast path, so how you write a function
determines how fast it runs.</p>

<h2>Definition and calling</h2>

<pre><code>def add(a, b):
    return a + b

print(add(2, 3))</code></pre>

<p>A function with no <code>return</code> returns <code>None</code>. Arguments are
positional only — there are no keyword arguments and no defaults.</p>

<div class="note warn"><strong>No arity check on your own functions.</strong> The call site
does not compare the argument count to the parameter list. A missing argument arrives as
<code>None</code> and an extra one is ignored, so the failure surfaces wherever the value is
first used — often a type error one level down. Builtins do check their arguments, and they
name themselves when they refuse:</p>

<pre><code>def greet(name, punctuation):
    return name + punctuation

print(greet("hi"))</code></pre>

<pre><code>pyrel: '+': value is not an object</code></pre>
</div>

<p>Guard the boundary yourself when it matters — <code>assert(punctuation != None)</code> at
the top of the function turns a confusing error at a distance into a clear one on the spot.</p>

<h2>Recursion</h2>

<p>Recursion is the normal way to loop over a tree, and it is depth-limited. The
interpreter stops at 2000 nested calls and reports it rather than smashing the C stack:</p>

<pre><code>def depth(n):
    if n == 0:
        return 0
    return 1 + depth(n - 1)

print(depth(1500))</code></pre>

<div class="note warn"><strong>Limit.</strong> Deep recursion is a program error in Pyrel,
not a supported style. If you need millions of frames, use a list as an explicit stack.</div>

<h2>First-class functions</h2>

<p>Functions and lambdas are values. They can be stored, passed, returned, and put in
lists.</p>

<pre><code>def apply(fn, xs):
    out = []
    for x in xs:
        out.append(fn(x))
    return out

print(apply(lambda v: v * v, [1, 2, 3]))</code></pre>

<pre><code>[1, 4, 9]</code></pre>

<p>The builtin <code>map</code>, <code>filter</code> and <code>reduce</code> do the same
job without the loop, and the fluent list methods <code>where</code> and
<code>select</code> do it as a chain.</p>

<h2>Closures: the honest answer</h2>

<p>Lambdas are first class but they do not capture enclosing function locals. A free name
inside a lambda resolves to a global. This is a real limitation and it is documented
rather than papered over:</p>

<pre><code>factor = 10

def scaled(xs):
    return xs.select(lambda v: v * factor)

print(scaled([1, 2, 3]))</code></pre>

<pre><code>[10, 20, 30]</code></pre>

<p>Move <code>factor</code> inside <code>scaled</code> and the lambda will not see it. The
workaround is to pass the value as an argument or store it on an object.</p>

<h2>Methods</h2>

<pre><code>class Counter:
    def __init__(self, start):
        self.value = start
    def tick(self):
        self.value += 1
        return self.value

c = Counter(10)
print(c.tick())
print(c.tick())</code></pre>

<p><code>self</code> is passed explicitly and is not a keyword — any first parameter name
works, but <code>self</code> is the convention and the resolver assumes nothing about it.</p>

<h2>Making a function fast</h2>

<p>The native backend lowers a function to SSA when all of these hold:</p>

<ul>
<li>it is a top-level <code>def</code>, not a method, lambda or nested function;</li>
<li>the name is assigned exactly once in the whole program;</li>
<li>it takes at most four parameters;</li>
<li>every value it touches is an int or a bool — no strings, lists, floats or objects;</li>
<li>every function it calls is also eligible.</li>
</ul>

<p>When those hold you get machine code with values in registers. When they do not, the
function still gets compiled — through the generic boxed path — so the program is correct
either way. <code>pyrel ir file.pyl</code> shows which side of the line each function fell on.</p>

<pre><code>def sum_to(n):
    total = 0
    i = 0
    while i &lt;= n:
        total += i
        i += 1
    return total

print(sum_to(1000000))</code></pre>

<p>That one is pure integer arithmetic with two locals, so it takes the fast path:
values live in registers, the loop is a compare and a jump, and nothing allocates.</p>

<h2>Memoisation</h2>

<p>Pyrel memoises pure self-recursive functions automatically. The first call computes;
later calls with the same arguments hit a probe at function entry and return the stored
result. That is why the naive exponential <code>fib</code> below finishes at all:</p>

<pre><code>def fib(n):
    if n &lt; 2:
        return n
    return fib(n - 1) + fib(n - 2)

print(fib(32))</code></pre>

<p>Without memoisation this is 2.1 million calls. With it, it is a few dozen — the tree
collapses to one evaluation per distinct argument. The probe is only installed when the
function is provably pure: integer or boolean parameters and return, no globals written,
no calls to impure builtins.</p>

<div class="note"><strong>Trade.</strong> Memoisation changes asymptotic cost, so a
memoised function is not a fair benchmark against a non-memoised one. The performance
chapter separates the two.</div>
""",
    lede="Positional arguments, recursion limits, first-class functions, and the exact rules that decide whether a function becomes machine code.",
    desc="Pyrel functions: definition, recursion limits, first-class values, closures, methods, memoisation and native fast-path eligibility.",
)


PAGES["collections.html"] = page(
    "Collections",
    """
<p>Lists and dictionaries are the two containers. Both live in the arena, both grow by
copying, and neither is reference-counted.</p>

<h2>Lists</h2>

<pre><code>xs = [3, 1, 2]
xs.append(4)
xs[0] = 9
print(xs)
print(xs[1:3])
print(len(xs))</code></pre>

<pre><code>[9, 1, 2, 4]
[1, 2]
4</code></pre>

<p>Indexing is bounds-checked on every access. Reading past the end is a fatal error with
the index in the message; it can never return junk:</p>

<pre><code>pyrel: list index out of range</code></pre>

<h3>List methods</h3>

<table>
<thead><tr><th>method</th><th>result</th></tr></thead>
<tbody>
<tr><td><code>append(x)</code></td><td>adds one element, returns None</td></tr>
<tr><td><code>pop()</code></td><td>removes and returns the last element</td></tr>
<tr><td><code>clear()</code></td><td>removes everything</td></tr>
<tr><td><code>reverse()</code></td><td>reverses in place</td></tr>
<tr><td><code>where(fn)</code></td><td>new list of elements where <code>fn</code> is truthy</td></tr>
<tr><td><code>select(fn)</code></td><td>new list of <code>fn(x)</code> for each element</td></tr>
<tr><td><code>orderby()</code></td><td>new list in ascending order; takes no key function</td></tr>
<tr><td><code>first()</code>, <code>last()</code></td><td>endpoints, or None when the list is empty</td></tr>
<tr><td><code>count()</code></td><td>element count</td></tr>
<tr><td><code>any(fn)</code>, <code>all(fn)</code></td><td>predicate over the list; <code>fn</code> optional</td></tr>
</tbody>
</table>

<p><code>where</code> and <code>select</code> return new lists and leave the original
alone, so they chain cleanly. The mutating methods return <code>None</code>, which means
<code>xs.append(1).append(2)</code> fails — chain only the transforming ones.</p>

<pre><code>xs = [1, 2, 3, 4, 5, 6]
print(xs.where(lambda v: v % 2 == 0).select(lambda v: v * 10))</code></pre>

<pre><code>[20, 40, 60]</code></pre>

<h2>Dictionaries</h2>

<pre><code>d = {"a": 1, "b": 2}
d["c"] = 3
print(d["a"])
print(sorted(keys(d)))
print(values(d))
print("b" in d)
delete(d, "b")
print(len(d))</code></pre>

<pre><code>1
['a', 'b', 'c']
[1, 2, 3]
True
2</code></pre>

<p>Iteration order is hash order, and it is not insertion order. Two dictionaries built
from the same pairs in a different sequence will usually list their keys differently, so
sort the keys when the order is going to be visible:</p>

<pre><code>d = {}
d["one"] = 1
d["two"] = 2
d["three"] = 3
print(sorted(keys(d)))</code></pre>

<pre><code>['one', 'three', 'two']</code></pre>

<p>Keys are strings or integers. Reads are fatal rather than returning <code>None</code>,
which is the one place Pyrel is stricter than Python:</p>

<pre><code>pyrel: dictionary key not found</code></pre>

<p>Use <code>get(d, key, default)</code> when absence is expected. Removing a key that is
not there is silent — <code>delete</code> does not report the miss.</p>

<h2>Iteration</h2>

<p>Loop targets are single names. There is no tuple unpacking in a <code>for</code> header,
so the helpers that produce pairs are indexed inside the body:</p>

<pre><code>for pair in enumerate(["a", "b"]):
    print(str(pair[0]) + " " + pair[1])

for pair in zip([1, 2], [10, 20]):
    print(pair[0] + pair[1])

for k in keys({"x": 1, "y": 2}):
    print(k)</code></pre>

<pre><code>0 a
1 b
11
22
x
y</code></pre>

<p>The last two lines show hash order again — a two-key dictionary may print either way
round. Dictionaries are not iterable themselves; <code>keys</code> is the way in.</p>

<h2>Sorting</h2>

<pre><code>xs = [3, 1, 2]
print(sorted(xs))
print(xs.orderby())
print(sorted([3.5, 1, 2]))</code></pre>

<pre><code>[1, 2, 3]
[1, 2, 3]
[1, 2, 3.5]</code></pre>

<p><code>sorted</code> returns a new list and accepts exactly one argument. There is no key
function — map into a list of pairs, sort, and map back if you need a custom order.
All-integer lists sort through a radix path; everything else goes through a merge sort.
Mixed int and float compare numerically, strings compare bytewise.</p>

<h2>Text</h2>

<pre><code>parts = split("a,b,c", ",")
print(parts)
print(join(parts, "-"))
print("hi".upper() + "HO".lower())
print("  padded  ".strip())
print(format("{0}-{1}", 7, 9))</code></pre>

<pre><code>['a', 'b', 'c']
a-b-c
hiho
padded
7-9</code></pre>

<p><code>split</code> defaults to a single space as its separator, and consecutive
separators produce empty fields. The case and whitespace helpers are methods on the string;
<code>join</code>, <code>split</code> and <code>format</code> exist in both forms, with the
receiver first in the method and last in the function. Both are listed in the
<a href="builtins.html">reference</a>.</p>

<h2>The standard library</h2>

<p><code>stdlib/lists.pyl</code>, <code>strings.pyl</code>, <code>stats.pyl</code> and
<code>tensrflow.pyl</code> are ordinary Pyrel modules built on these primitives. Read
them before writing your own helper — they are short, and they show the idioms.</p>
""",
    lede="Lists, dictionaries, slicing, sorting and the string helpers — with the exact failure modes.",
    desc="Pyrel collections: lists, dictionaries, iteration, sorting, string helpers and the standard library modules.",
)


PAGES["objects.html"] = page(
    "Objects",
    """
<p>Pyrel has one object model: classes with methods, no inheritance, and instances that are
attribute bags. <code>struct</code> and <code>enum</code> are syntax over that same model rather
than a second runtime type system. Lists are the dynamic arrays and dicts are the hash maps;
both are documented in <a href="collections.html">Collections</a>.</p>

<h2>Classes</h2>

<pre><code>class Point:
    def __init__(self, x, y):
        self.x = x
        self.y = y
    def sum(self):
        return self.x + self.y

p = Point(2, 3)
print(p.x)
print(p.sum())</code></pre>

<p><code>__init__</code> is called by the constructor. There is no <code>__str__</code>,
no operator overloading, and no property machinery: a method is a function that takes
<code>self</code> and an attribute is a slot in a hash map.</p>

<h2>Java-shaped sugar</h2>

<p><code>null</code>, <code>true</code> and <code>false</code> are aliases for the existing
values. <code>this</code> is rewritten to <code>self</code> by the lexer. <code>new</code> before
a call is ignored, and <code>public</code>, <code>private</code>, <code>final</code> and
<code>static</code> are accepted before declarations without runtime effect. They are syntax
conveniences, not a type system.</p>

<pre><code>public final class Box:
    def __init__(this, value):
        this.value = value

b = new Box(7)
print(b.value)</code></pre>

<p>C-style loops are sugar too. <code>for (i = 0; i &lt; 5; i++):</code> becomes an initial
assignment plus a <code>while</code> loop with the step appended to the body. Postfix
<code>++</code> and <code>--</code> become <code>+= 1</code> and <code>-= 1</code>. No new
opcode is involved, so both work on every backend.</p>

<h2>Coming from Python</h2>

<p>Annotations are ignored, so Python-style signatures parse as ordinary definitions.
Tuple unpacking, chained comparisons, <code>not in</code>, <code>bool()</code> and
<code>//=</code>, <code>%=</code>, <code>**=</code> are accepted. A ternary expression
rewrites to <code>select(c, a, b)</code>, which evaluates both branches eagerly — if the
branches have side effects, rewrite them by hand.</p>

<h2>Coming from Ruby</h2>

<p>Ruby-shaped aliases map onto the same nodes: <code>nil</code>, <code>puts</code>,
<code>elsif</code>, <code>&amp;&amp;</code>, <code>||</code> and <code>!</code> are the familiar
Pyrel values and operators under other names. <code>unless</code> and <code>until</code>
rewrite to negated <code>if</code> and <code>while</code>; <code>require "name"</code> imports
a module; <code>end</code> is a no-op line. Lists also have <code>each</code>, which calls a
one-argument function per item.</p>

<p>Blocks may omit the colon, with <code>end</code> accepted as a no-op line.
Symbols, <code>%w[...]</code> arrays, <code>..</code> and <code>...</code>
ranges, hash labels and bare <code>puts "text"</code> are sugar over existing
nodes. <code>||=</code> assigns only when the current value is falsy. Ruby's
attached block syntax, interpolation, <code>attr_accessor</code> and exception
handling are still outside this layer.</p>

<h2>Structs</h2>

<p>A <code>struct</code> lists its fields once. The parser turns it into an ordinary class with
a generated <code>__init__</code> that assigns each field from a same-named argument. Nothing
new is added to the runtime, so structs work on all three backends.</p>

<pre><code>struct Point:
    x
    y

p = Point(3, 4)
p.x = 9
print(p.x)</code></pre>

<h2>Enums as tagged values</h2>

<p>An <code>enum</code> declares its variants. The generated constructor takes a tag and a
payload: <code>Outcome("Ok", 42)</code>. It asserts that the tag is one of the declared names,
stores <code>tag</code> and <code>value</code>, and provides <code>has(tag)</code> for a simple
check. This is a tagged union without pattern syntax — branch on <code>tag</code> or
<code>has</code>, then read <code>value</code>.</p>

<pre><code>enum Outcome:
    Ok
    Err

r = Outcome("Ok", 42)
print(r.has("Ok"))
print(r.has("Err"))
print(r.value)</code></pre>

<h2>Inheritance</h2>

<p>A class may name up to eight bases: <code>class Dog(Animal, Pet):</code>. Attribute and
method lookup walks the instance fields, then each base left to right and depth first.
Bases are resolved lazily on first use, so declaration order works the way you would
expect. There is no C3 linearisation and no method overrides with different arities.</p>

<pre><code>class Animal:
    def __init__(this, name):
        this.name = name
    def speak(this):
        return this.name + " makes a sound"

class Dog(Animal):
    def speak(this):
        return this.name + " barks"
    def parent_speak(this):
        return super(this, "speak")()

d = Dog("Rex")
print(d.speak())
print(d.parent_speak())
print(isinstance(d, Animal))</code></pre>

<p><code>super(instance, name)</code> returns a bound method from the base class; call it
with <code>()</code>. <code>isinstance(value, Class)</code> walks the same chain. Both are
runtime builtins and work on all three backends. Composition still works — a class can hold
another object and delegate to it — but it is no longer the only way to share behaviour.</p>

<h2>Attribute rules</h2>

<ul>
<li>Reading an attribute that was never set is fatal: <code>pyrel: attribute not found</code>.</li>
<li>Assigning to <code>self.anything</code> creates the slot on first use.</li>
<li>Attributes are not typed, not ordered, and not shared between instances.</li>
<li>A method is just a function stored on the class; <code>self</code> is the first parameter and is not a keyword.</li>
<li>Constructors are the <code>__init__</code> method, called by the class when invoked with arguments.</li>
</ul>

<h2>Identity and equality</h2>

<p><code>==</code> on two instances compares identity, not contents. There is no
<code>__eq__</code>. If you want value equality, write a method for it:</p>

<pre><code>class Vec:
    def __init__(self, x, y):
        self.x = x
        self.y = y
    def equals(self, other):
        return self.x == other.x and self.y == other.y

print(Vec(1, 2).equals(Vec(1, 2)))</code></pre>

<h2>Objects and the fast path</h2>

<p>Objects are boxed and dynamically dispatched, so methods never enter the SSA IR path.
That is fine: the fast path exists for numeric kernels, and object-oriented code pays the
same per-operation cost as the interpreter's generic path — which is still a compiled
call, not an interpretation step.</p>

<p>If a method turns out to be a hot numeric loop, the fix is to move the loop into a
plain function that takes numbers and returns a number, and call it from the method.</p>

<h2>When to use a class</h2>

<p>Use one when the data has behaviour that belongs with it and the shape is stable. For
records that only carry fields, a dictionary is cheaper and reads the same. For numeric
work, a list of numbers beats a list of instances every time — no dispatch, no attribute
lookup, and the compiler can see the arithmetic.</p>
""",
    lede="One object model, one inheritance chain, and the moments where a dictionary is the better tool.",
    desc="Pyrel objects: classes, methods, inheritance, attribute rules, identity, and how objects interact with the native fast path.",
)


PAGES["modules.html"] = page(
    "Modules and stdlib",
    """
<p>A module is a namespace you can import. Builtin modules are written in C and registered
at startup; everything else is a <code>.pyl</code> file found on the search path.</p>

<h2>Import forms</h2>

<pre><code>import math
import math as m
from math import sqrt
from math import *</code></pre>

<p><code>import name</code> binds the module object. <code>from name import thing</code>
binds one attribute. <code>from name import *</code> copies every attribute into globals,
which is convenient in a scratch file and a bad idea in a library.</p>

<h2>Search order</h2>

<ol>
<li>the directory of the file being run;</li>
<li><code>stdlib/</code> beside the compiler binary;</li>
<li>each directory listed in <code>PYREL_PATH</code>, separated by <code>;</code> on Windows and <code>:</code> elsewhere.</li>
</ol>

<p>A module name resolves to <code>name.pyl</code>. Builtin modules win over files,
so you cannot shadow <code>math</code> with your own file.</p>

<h2>Writing a module</h2>

<p>A module is just a file. Top-level <code>def</code>s and assignments become its
attributes; nothing is private.</p>

<pre><code>def clamp01(v):
    if v &lt; 0.0:
        return 0.0
    if v &gt; 1.0:
        return 1.0
    return v

def lerp01(a, b, t):
    return a + (b - a) * clamp01(t)

version = "1.0"</code></pre>

<p>Save that as <code>util.pyl</code> and <code>import util</code> gives you
<code>util.clamp01</code>. A module body runs once per import; there is no cache
invalidation and no reload.</p>

<h2>Builtin modules</h2>

<table>
<thead><tr><th>module</th><th>contents</th></tr></thead>
<tbody>
<tr><td><code>math</code></td><td><code>pi</code>, <code>e</code>, <code>sqrt</code>, <code>pow</code>, <code>floor</code>, <code>ceil</code>, <code>round</code></td></tr>
<tr><td><code>sys</code></td><td><code>version</code>, <code>platform</code>, <code>exit</code>, <code>argv</code></td></tr>
<tr><td><code>time</code></td><td><code>now</code>, <code>ticks</code>, <code>nanos</code></td></tr>
<tr><td><code>parallel</code></td><td><code>map</code>, <code>filter</code>, <code>for_each</code>, <code>reduce</code>, <code>workers</code>, <code>set_workers</code></td></tr>
</tbody>
</table>

<p>Everything else — <code>os_*</code>, <code>path_*</code>, <code>json_*</code>,
<code>regex_*</code>, <code>csv_*</code>, <code>http_*</code> — is a global builtin
function rather than a module, so it is always in scope.</p>

<h2>The shipped library</h2>

<h3>lists.pyl</h3>
<p>Chunking, flattening, uniqueness and the folds that the builtins do not cover.</p>

<h3>strings.pyl</h3>
<p>Padding, repetition, case conversion helpers and simple word splitting.</p>

<h3>stats.pyl</h3>
<p>Mean, variance, standard deviation and percentiles over a list of numbers.</p>

<h3>tensrflow.pyl</h3>
<p>A compact numeric library: matrix construction, <code>matmul</code>, transpose,
elementwise activation, mean squared error, and a gradient-descent <code>train</code>
loop. It exists to show that a real workload can be written in the language, not to
compete with anything.</p>

<pre><code>import tensrflow as tf

A = [[1.0, 2.0], [3.0, 4.0]]
print(tf.matmul(A, A))
print(tf.sigmoid(0.0))</code></pre>

<h2>JSON, CSV, regex</h2>

<pre><code>v = json_parse("{\\"a\\": [1, 2, 3]}")
print(v["a"][1])
print(json_stringify(v))

rows = csv_parse("a,b\\n1,2")
print(rows[1][0])

print(regex_match("^ab+c$", "abbbc"))
print(regex_find("[0-9]+", "x42y7"))</code></pre>

<p>JSON objects become dictionaries, arrays become lists, and <code>null</code> becomes
<code>None</code>. Stringifying reverses it. Regex uses the classic syntax subset —
character classes, anchors, quantifiers, groups, alternation.</p>
""",
    lede="Import forms, search order, the four builtin modules, the shipped library, and how to write your own.",
    desc="Pyrel modules: imports, search path, builtin modules, stdlib modules, JSON, CSV and regex.",
)


PAGES["errors.html"] = page(
    "Errors and safety",
    """
<p>There are no exceptions in the control-flow sense. An operation that cannot be completed
reports the failure and exits with a non-zero status. The message names the file, the line
and the call frames that led there. If you want to handle a failure in the program itself,
use a <code>Result</code> instead of letting the runtime stop.</p>

<h2>The shape of a message</h2>

<pre><code>pyrel: division by zero
  at examples/bad.pyl:2:11
  in inner at examples/bad.pyl:1
  in outer at examples/bad.pyl:4</code></pre>

<p>The interpreter and the VM track the current statement and the active function frames,
so a failure prints the source position and a readable stack from innermost frame outward.
Parse errors print <code>file.pyl:12:4: message</code> followed by the offending line and a
caret under the column. Native executables start without the C runtime's standard streams,
so they write diagnostics straight to the OS error handle; a native fault names the source
file, though its line field is currently zero.</p>

<h2>Results you can handle</h2>

<p><code>ok(value)</code> and <code>err(value)</code> build a Result. <code>is_ok</code>,
<code>is_err</code>, <code>unwrap</code> and <code>unwrap_err</code> inspect it. Unwrapping
the wrong side reports a named error with the Result's message instead of crashing. There is
no <code>try</code> and no exception unwinding: a Result is an ordinary value you pass and
branch on.</p>

<pre><code>r = ok(42)
print(is_ok(r))
print(unwrap(r))
e = err("boom")
print(unwrap_err(e))</code></pre>

<h2>What is checked, always</h2>

<table>
<thead><tr><th>check</th><th>trigger</th></tr></thead>
<tbody>
<tr><td>list bounds</td><td>read or write past the end</td></tr>
<tr><td>string bounds</td><td>index past the end</td></tr>
<tr><td>buffer bounds</td><td>index past the allocation</td></tr>
<tr><td>dictionary key</td><td>read of a key that was never inserted</td></tr>
<tr><td>division</td><td>divide or modulo by zero, integer or float</td></tr>
<tr><td>shift count</td><td>negative or above 63</td></tr>
<tr><td>allocation size</td><td>negative or above 256 MB for one buffer</td></tr>
<tr><td>call arity</td><td>builtins and user functions; a wrong count names the function, expected count and given count</td></tr>
<tr><td>recursion depth</td><td>more than 2000 nested calls</td></tr>
<tr><td>expression depth</td><td>more than 1000 levels of nesting</td></tr>
</tbody>
</table>

<p>These are unconditional. There is no flag to disable bounds checking, because a mode
that turns it off is a mode that ships the bug.</p>

<h2>Integer overflow</h2>

<p>Integers are 61-bit signed. Addition, subtraction and multiplication are checked; an
overflow does not wrap and does not trap — the value promotes to a float, which is exact
up to 2^53 and approximate after that.</p>

<pre><code>a = 4611686018427387904
print(a * 2)
print(a * 2 + 1)</code></pre>

<pre><code>9.22337e+18
9.22337e+18</code></pre>

<p>The second line is the honest consequence: past 2^53, consecutive integers stop being
representable, so <code>+1</code> disappears. If you need exact arithmetic above that
range, you need a different type, and Pyrel does not have one.</p>

<h2>Compile-time checks</h2>

<p>The resolver runs before execution and refuses programs that cannot be correct:</p>

<ul>
<li><code>break</code> or <code>continue</code> outside a loop;</li>
<li><code>return</code> outside a function;</li>
<li>assignment to a name that is read before any assignment on some path;</li>
<li>duplicate parameters;</li>
<li>assignment to a <code>for</code> loop variable inside the body.</li>
</ul>

<p><code>pyrel check file.pyl</code> adds softer analysis: unreachable statements,
self-assignment, constant conditions, division by a literal zero.</p>

<h2>Memory safety</h2>

<p>Every object the runtime hands out is validated before use. The check is three tests,
in this order:</p>

<pre><code>value is a tagged pointer, not an integer
the address lies inside the arena reservation
the object header magic still matches</code></pre>

<p>A corrupt value fails one of those and produces <code>pyrel: pointer outside the object
region</code> or <code>pyrel: object header is corrupt</code>. It cannot dereference
garbage. This is what lets the runtime skip a collector: nothing is freed, so nothing can
be freed twice, and everything reachable stays valid until the process exits.</p>

<h2>What is not caught</h2>

<div class="note warn">
<p style="margin:0">A bug in the compiler or runtime itself. A malformed program that
exposes one will crash or misbehave — the guarantees cover the language, not the
implementation. If you find one, the reproduction belongs in the issue tracker with the
<code>.pyl</code> file attached.</p>
</div>
""",
    lede="One line to stderr and a non-zero exit. Here is exactly what gets checked, what gets caught before the program starts, and what overflow actually does.",
    desc="Pyrel errors and safety: bounds checks, division, arity, recursion limits, overflow promotion and memory validation.",
)


def emit():
    LANDING and write("index.html", landing(
        LANDING["index.html"],
        desc="Pyrel is a small language that compiles straight to x86-64 machine code with its own assembler and linker. No gcc, no JIT, no GC.",
    ))
    for name, html in PAGES.items():
        write(name, html)
