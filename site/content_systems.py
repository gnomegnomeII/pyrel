from build import page, write

PAGES = {}


PAGES["memory.html"] = page(
    "Memory model",
    """
<p>Pyrel does not have a garbage collector. It does not have a reference counter either.
Every object the runtime hands out comes from one contiguous reservation, nothing is ever
freed, and the process exit is the deallocation. That single decision removes a whole
class of costs and bugs, and it buys the latency numbers on the performance page.</p>

<h2>One reservation</h2>

<p>At startup the runtime asks the operating system to <em>reserve</em> 8 GiB of address
space. Reserve, not commit: on Windows that is one <code>VirtualAlloc(MEM_RESERVE)</code>,
on POSIX one <code>mmap(PROT_NONE)</code>. Reserving costs nothing, touches nothing, and
shows up in no process working set. If 8 GiB cannot be reserved — a constrained container,
a 32-bit host — the runtime retries downwards and settles at 64 MiB.</p>

<p>Pages become real only as the bump pointer walks over them. Commit happens in 64 KiB
blocks under an atomic lock, so ten threads allocating at once cause one commit, not ten.</p>

<table>
<thead><tr><th>constant</th><th>value</th><th>why</th></tr></thead>
<tbody>
<tr><td><code>PYREL_RESERVE_BYTES</code></td><td>8 GiB</td><td>Address space is free; sizing it generously means never growing the region.</td></tr>
<tr><td><code>PYREL_RESERVE_MIN</code></td><td>64 MiB</td><td>The floor when reservation fails. Enough for real programs, small enough to survive anywhere.</td></tr>
<tr><td><code>PYREL_COMMIT_BLOCK</code></td><td>64 KiB</td><td>One commit syscall per block instead of one per allocation.</td></tr>
<tr><td><code>PYREL_GRAB</code></td><td>16 KiB</td><td>A thread's private bump window. Allocations inside it need no atomics.</td></tr>
<tr><td><code>PYREL_SLOTS</code></td><td>96</td><td>Thread slots in an open-addressed table, 8 probes deep.</td></tr>
</tbody>
</table>

<h2>Per-thread bump windows</h2>

<p>A single atomic bump pointer would serialise every allocation. Instead each thread owns
a 16 KiB window and bumps a plain pointer inside it. When the window runs out, the thread
takes a new 16 KiB grab from the global pointer. With four threads and small objects, the
contended path is hit roughly once per 16 KiB of allocation, not once per object.</p>

<pre><code>thread asks for n bytes
  window has room      -> return cur, cur += n          (no atomics)
  window exhausted     -> reserve 16 KiB globally, retry
region needs pages     -> commit 64 KiB, under a lock  (rare)</code></pre>

<p>Slots are found by hashing the platform thread id and probing forward. A slot is claimed
once and released when the thread exits. Because the hash table is fixed-size, a program
that creates more than a hundred long-lived threads will share windows rather than grow the
table — the fallback is a global atomic, still correct, just slower.</p>

<h2>Why not free anything</h2>

<p>Once nothing is freed, several problems disappear at once:</p>

<ul>
<li><strong>No dangling references.</strong> A value that was reachable stays readable. There is no use-after-free.</li>
<li><strong>No double free.</strong> There is no free.</li>
<li><strong>No collector pause.</strong> Latency is bounded by the operation, never by a sweep.</li>
<li><strong>No write barriers.</strong> Stores do not have to inform anything.</li>
<li><strong>No finalisers, no weak tables, no resurrection.</strong> Nothing to get subtly wrong.</li>
</ul>

<p>The cost is equally clear: memory grows monotonically. A long-running server that
allocates per request will exhaust the region. This is the honest trade, and it is why
Pyrel is aimed at tools and scripts that run and exit, not at daemons that must run for
weeks.</p>

<div class="note warn"><strong>Practical limit.</strong> With the 8 GiB reservation you can
allocate roughly 8 GiB before the bump pointer runs off the end; the runtime then reports
<code>pyrel: out of memory</code> and exits. Peak resident memory is what you actually
touched, not what you reserved — an idle interpreter sits around a megabyte.</div>

<h2>Frame stacks are separate</h2>

<p>Call frames do not live in the arena. Each thread gets its own stack reservation —
2 MiB of address space, committed in 64 KiB steps as recursion goes deeper. The stack
never moves, because the interpreter caches a frame base per activation and a moving
stack would invalidate it the first time a function recursed past the current capacity.</p>

<p>That design is also what makes the 2000-call recursion limit a clean error rather than
a crash: the runtime knows exactly how much stack it has committed and refuses to exceed
it.</p>

<h2>Validating a value</h2>

<p>Any value the runtime receives from user code is checked before it is dereferenced.
The check is cheap and it is always on:</p>

<pre><code>static int owns(Value v) {
  if (!V_IS_OBJ(v)) return 0;                 /* tagged integer, not a pointer */
  if (!pyrel_owns(p, sizeof(Obj))) return 0;  /* outside every block we handed out */
  return ((Obj *)p)->magic == PYREL_OBJ_MAGIC;
}</code></pre>

<p><code>pyrel_owns</code> is an interval test against the reservation plus a per-block
check, so it is O(1) and needs no lock: the arena only ever grows upward, and blocks are
never unmapped while the process lives.</p>

<h2>Measuring it</h2>

<p>Two exported counters answer the usual questions:</p>

<table>
<thead><tr><th>function</th><th>meaning</th></tr></thead>
<tbody>
<tr><td><code>pyrel_used()</code></td><td>bytes handed out by the bump pointer</td></tr>
<tr><td><code>pyrel_committed()</code></td><td>bytes the OS has actually backed with pages</td></tr>
</tbody>
</table>

<p>On a hello-world the difference is stark: a few hundred kilobytes used, and committed
memory that grows in 64 KiB steps only where objects live.</p>

<h2>What this is not</h2>

<p>It is not a safe memory model in the Rust sense. There is no borrow checker, no lifetime
analysis, no proof that a reference outlives its use. What it provides is narrower and
still useful: no use-after-free, no double free, no collector pause, and a hard failure
with a clear message when a value is not what it claims to be.</p>

<p>Automatic checks sit at every boundary that can receive untrusted data. Element counts
are checked for overflow before allocation, file reads verify their length, recursive value
printing and JSON parsing stop at a depth limit, empty separators are rejected, format
indexes are range-checked, HTTP chunk sizes are bounded by the bytes received and regex
patterns are capped. HTTPS arguments are validated before `curl` sees them. A hostile
program gets a named Pyrel error, not a host crash.</p>
""",
    lede="One 8 GiB reservation, 64 KiB commits, 16 KiB per-thread windows, and nothing ever freed.",
    desc="How Pyrel manages memory: a single reservation, lazy commit, per-thread bump windows and why there is no garbage collector.",
)


PAGES["concurrency.html"] = page(
    "Concurrency",
    """
<p>The <code>parallel</code> module runs a function over a list on a pool of worker
threads. It is built for the shape that actually parallelises well — a pure function over
independent elements — and it refuses the shapes that do not.</p>

<h2>The module</h2>

<table>
<thead><tr><th>call</th><th>returns</th></tr></thead>
<tbody>
<tr><td><code>parallel.map(fn, xs)</code></td><td>list of <code>fn(x)</code></td></tr>
<tr><td><code>parallel.filter(fn, xs)</code></td><td>elements where <code>fn(x)</code> is truthy</td></tr>
<tr><td><code>parallel.for_each(fn, xs)</code></td><td>None; runs for the side effects</td></tr>
<tr><td><code>parallel.reduce(fn, xs, init)</code></td><td>folded value</td></tr>
<tr><td><code>parallel.workers()</code></td><td>threads in the pool, including the caller</td></tr>
<tr><td><code>parallel.set_workers(n)</code></td><td>None; must run before the first job</td></tr>
</tbody>
</table>

<pre><code>import parallel

def scale(v):
    return v * v + 1

xs = range(1000)
print(parallel.map(scale, xs)[:5])
print(parallel.workers())</code></pre>

<h2>The pool</h2>

<p>The pool is created on first use, sized to the machine's core count minus the calling
thread, capped at 64. It is persistent: workers park on a condition variable between jobs
and wake when work arrives. Creating a pool per call would cost more than most jobs.</p>

<p>Work is split into contiguous index ranges, one per worker, with the caller taking a
share. For a list of <em>n</em> elements and <em>k</em> workers each range is about
<em>n/k</em> long. There is no work stealing: ranges are equal-sized, so a very uneven
function will leave workers idle at the end.</p>

<h2>What the runtime refuses</h2>

<p>Threads share globals, and unsynchronised writes to a global from several workers is a
data race. Rather than let it happen, the runtime checks:</p>

<pre><code>pyrel: cannot assign to global 'total' from a worker thread</code></pre>

<p>A worker may read a global that was defined before the job started. It may not assign
one. That rule catches the most common parallel bug — an accumulator — at the first write
instead of at the wrong answer.</p>

<p>To accumulate, return values and combine them. <code>parallel.reduce</code> exists for
exactly this: it folds per-worker partial results on the calling thread.</p>

<pre><code>import parallel

def add(a, b):
    return a + b

xs = range(1, 1001)
print(parallel.reduce(add, xs, 0))</code></pre>

<h2>Shutdown</h2>

<p>Workers are woken and joined from an <code>atexit</code> hook, which is why a Pyrel
program must leave through <code>exit()</code> rather than returning from the entry point.
The native backend's stub does exactly that: it calls the C runtime's <code>exit</code>
with the program's status, so stdio flushes and the pool joins in the right order.</p>

<p>Shutdown sets a quit flag, wakes every worker, and waits on all handles. If a worker
does not leave within a grace period — a bug in the runtime, not in user code — the
process terminates that thread rather than hanging on exit.</p>

<h2>When it helps</h2>

<p>Parallelism pays when the per-element work is large compared to the dispatch cost.</p>

<table>
<thead><tr><th>workload</th><th>verdict</th></tr></thead>
<tbody>
<tr><td>integer arithmetic over 10k+ elements</td><td>scales close to linearly</td></tr>
<tr><td>string building over 100 elements</td><td>slower than sequential; dispatch dominates</td></tr>
<tr><td>I/O per element</td><td>unpredictable; the pool has no I/O awareness</td></tr>
<tr><td>anything that writes a global</td><td>refused by the runtime</td></tr>
</tbody>
</table>

<p>The measurement harness in <code>bench/par_test.pyl</code> checks that the parallel
result matches the sequential result exactly — a correctness gate, not a speed gate. Any
divergence is a bug, and the suite treats it as one.</p>
""",
    lede="A persistent pool, equal index ranges, no work stealing, and a runtime that refuses unsynchronised global writes.",
    desc="Pyrel concurrency: the parallel module, the persistent worker pool, its rules and its shutdown path.",
)


PAGES["native.html"] = page(
    "Native backend",
    """
<p>This is the part that makes Pyrel interesting: the compiler does not hand assembly to a
system assembler and it does not hand an object file to a system linker. It writes machine
code, encodes it into a COFF object, and links that object into a PE32+ executable using
code that lives in the same binary.</p>

<h2>The pipeline</h2>

<pre><code>source .pyl
  lexer        indentation-aware tokens
  parser       recursive descent + Pratt expressions
  resolver     every name becomes a slot or a global cell
  lowering     AST -> SSA IR, for functions that qualify
  optimise     const fold, DCE, prune, leaf inline
  regalloc     linear scan over nine registers
  emit         Intel-syntax assembly text
  assembler    two passes -> COFF object, in memory
  linker       PE32+ image, in memory
  write        one WriteFile call</code></pre>

<p>Nothing is written to disk between the assembler and the linker. The object file exists
as a buffer, the executable is built as a buffer, and the file appears once at the end.</p>

<h2>Two ABIs</h2>

<p>The emitted code follows the platform calling convention, so it can call into the C
runtime and be called from it.</p>

<table>
<thead><tr><th>target</th><th>integer arguments</th><th>return</th><th>extras</th></tr></thead>
<tbody>
<tr><td>Windows x86-64</td><td><code>rcx rdx r8 r9</code></td><td><code>rax</code></td><td>32 bytes of shadow space, callee-saved <code>rbx rbp rdi rsi r12-r15</code></td></tr>
<tr><td>Linux / macOS x86-64</td><td><code>rdi rsi rdx rcx</code></td><td><code>rax</code></td><td>no shadow space, red zone below <code>rsp</code></td></tr>
</tbody>
</table>

<p>macOS additionally needs an underscore prefix on C symbols, which the emitter applies
when it is built for Darwin. macOS output targets x86-64, so it runs natively on Intel
Macs and through Rosetta on Apple silicon.</p>

<h2>The boxed integer ABI</h2>

<p>Every Pyrel value is one 64-bit word. Integers are tagged in the low bits:</p>

<pre><code>integer x       stored as (x &lt;&lt; 2) | 1
True            3
False           7
everything else a pointer to an object header</code></pre>

<p>That encoding makes <code>V_IS_INT(v)</code> a single <code>and</code> plus a compare,
and makes arithmetic on small integers a shift instead of a memory load. The fast path
checks both operands, does the operation on the untagged values, and re-tags the result.
If either operand is not an integer, it falls back to the generic runtime call.</p>

<p>61 bits of range is the price: values above 2^60 would collide with the tag bits, so
they promote to float.</p>

<h2>What qualifies for the fast path</h2>

<p>Only functions whose values are all integers or booleans can be lowered to SSA, because
SSA has one type: <code>i64</code>. Strings, lists, floats and objects stay on the generic
boxed path. The complete list of conditions is in the Functions chapter; the practical
version is "pure integer code becomes machine code".</p>

<p>Every function still receives a generic body. The native entry point for an eligible
function is a wrapper that checks the argument tags and either jumps into the register
allocated body or falls through to the generic one. A wrong guess costs a branch, not a
crash.</p>

<h2>The assembler</h2>

<p><code>pyasm</code> is an Intel-syntax x86-64 assembler covering the subset the emitter
produces plus enough of the rest to be usable by hand: moves, arithmetic, bitwise
operations, compares, jumps, calls, stack operations, and the common addressing modes.
It runs two passes so forward jumps resolve, builds a symbol table, and writes a COFF
object with three sections.</p>

<table>
<thead><tr><th>section</th><th>contents</th></tr></thead>
<tbody>
<tr><td><code>.text</code></td><td>code</td></tr>
<tr><td><code>.data</code></td><td>initialised writable data</td></tr>
<tr><td><code>.rdata</code></td><td>read-only data: string literals, jump tables</td></tr>
</tbody>
</table>

<p>You can drive it directly. This is a complete program:</p>

<pre><code>.text
.global main
main:
  mov rax, 42
  ret</code></pre>

<pre><code>pyrel asm - -o out.obj</code></pre>

<h2>The linker</h2>

<p><code>pylink</code> reads COFF objects, resolves symbols across them and against
<code>libpyrelcore.a</code>, imports the DLL functions the runtime calls, lays out sections,
builds the import directory, and writes a PE32+ image with a proper entry point and
relocations. On Linux and macOS it produces ELF and Mach-O respectively.</p>

<p>The import table is fixed and small: <code>ucrtbase.dll</code>, <code>msvcrt.dll</code>,
<code>kernel32.dll</code> and <code>ws2_32.dll</code>. A Pyrel executable therefore depends
on the same CRT every C program does, and on nothing else.</p>

<h2>Entry and exit</h2>

<p>The link step prepends a small stub assembled from source. The stub calls the program's
<code>main</code>, then calls the C runtime's <code>exit</code> with the return value. That
call matters: leaving through <code>exit</code> flushes stdio and runs the
<code>atexit</code> hook that joins the worker pool. A bare <code>ret</code> from the entry
point would skip both, and would park the pool's threads inside a process that is tearing
down its own image.</p>

<h2>Build time</h2>

<p>Because nothing is spawned, the whole pipeline is a single process doing a few
milliseconds of work. Compiling <code>fib.pyl</code> to a running executable takes about
21 ms on the development machine; the same program through <code>gcc -O2</code> takes
about 400 ms.</p>
""",
    lede="How a Pyrel function becomes bytes: ABI, tagging, SSA eligibility, the in-house assembler and the in-house linker.",
    desc="The Pyrel native backend: pipeline, calling conventions, boxed integer ABI, in-house assembler and PE32+ linker.",
)


PAGES["ir.html"] = page(
    "The IR",
    """
<p>Between the AST and the assembly there is a small SSA representation. It exists for one
reason: to make integer functions fast without building a full optimising compiler. You can
see it with <code>pyrel ir file.pyl</code>.</p>

<h2>Shape</h2>

<p>A function owns three flat arenas — blocks, instructions, values. Nothing is
pointer-linked, so iteration is linear and cache-friendly. A function is a list of basic
blocks; each block ends in <code>jmp</code>, <code>br</code> or <code>ret</code>.</p>

<p>Values are the unit of data flow. There are no variable slots in the IR. A source-level
slot becomes an SSA value, and slots written inside a branch or loop are merged through
<strong>block parameters</strong>.</p>

<pre><code>header(n):
  br n &lt; 2, base, step

base:
  ret n

step:
  jmp header(fib(n-1) + fib(n-2))</code></pre>

<p>Block parameters replace phi nodes. A jump carries one argument per parameter of its
target, so the value flowing along each edge is written down explicitly. Jump arguments
live in a per-function pool and the terminator stores the pool offset; this keeps
instructions a fixed size.</p>

<h2>Opcodes</h2>

<table>
<thead><tr><th>group</th><th>operations</th></tr></thead>
<tbody>
<tr><td>constants</td><td><code>const.i64</code></td></tr>
<tr><td>arithmetic</td><td><code>add sub mul div mod neg</code></td></tr>
<tr><td>bitwise</td><td><code>and or xor not shl shr</code></td></tr>
<tr><td>compare</td><td><code>cmp</code> with condition code <code>eq ne lt le gt ge</code></td></tr>
<tr><td>calls</td><td><code>call fn&lt;id&gt;</code>, up to four arguments</td></tr>
<tr><td>control</td><td><code>jmp br ret</code></td></tr>
<tr><td>placeholder</td><td><code>copy</code></td></tr>
</tbody>
</table>

<p>Every value is <code>i64</code>. That is not a simplification of the language — the IR
only accepts functions where that is the whole story.</p>

<h2>Passes</h2>

<pre><code>lower -> fold -> DCE -> prune -> inline -> fold -> DCE -> prune -> regalloc</code></pre>

<p><strong>Lower</strong> walks the AST and builds SSA directly. An <code>if</code> becomes
a join block with one parameter per slot written in either arm. A <code>while</code> puts
every slot written in its body on both the header and the exit block, so
<code>break</code> and <code>continue</code> can jump out and in with the values they have
at that moment — all exits agree on shape by construction.</p>

<p><strong>Fold</strong> evaluates any instruction whose operands are all constants and
rewrites it as a <code>const</code>.</p>

<p><strong>DCE</strong> counts uses, including uses that appear as jump arguments, and then
compacts the instruction arena and remaps every operand. It runs after folding because
folding creates dead constants, and it runs again after inlining for the same reason.</p>

<p><strong>Prune</strong> empties unreachable blocks without renumbering, so block ids stay
stable and debugging output stays readable.</p>

<p><strong>Inline</strong> is leaf-only: a callee that contains no call of its own is cloned
into the caller, the call site is split into a continuation block with a single result
parameter, and growth is capped at 4000 instructions. Leaf-only keeps the pass from
exploding on mutually recursive functions.</p>

<h2>Register allocation</h2>

<p>Linear scan over a fixed file of nine registers:</p>

<table>
<thead><tr><th>class</th><th>registers</th><th>use</th></tr></thead>
<tbody>
<tr><td>caller-saved</td><td><code>rsi rdi r8 r9</code></td><td>values that die before the next call</td></tr>
<tr><td>callee-saved</td><td><code>rbx r12 r13 r14 r15</code></td><td>values that live across a call</td></tr>
</tbody>
</table>

<p>Intervals are not split. If a value spans a call, it goes to a callee-saved register or
to a stack slot; there is no spill-and-reload inside the interval itself. That is the
classic linear-scan trade, and it is why the allocator is a few hundred lines instead of a
few thousand.</p>

<h2>Eligibility</h2>

<p>A function enters the IR when it is a top-level definition, its name is bound exactly
once, it takes at most four parameters, every slot it mentions is int or bool, and every
function it calls is also eligible. Anything else stays on the generic path.</p>

<p>Every function still gets a generic body, which is the fallback the wrapper takes when
an argument fails the integer tag check at runtime.</p>

<h2>Reading the dump</h2>

<pre><code>$ pyrel ir bench/fib.pyl

fn fib (id 0, 1 params)
  b0(n0):
    %1 = const.i64 2
    %2 = cmp.lt n0, %1
    br %2, b1, b2
  b1:
    ret n0
  b2:
    ...
</code></pre>

<p>If a function you expected does not appear, the reason is one of the eligibility rules —
usually a string, a float, or a name that is reassigned somewhere in the file.</p>
""",
    lede="Three arenas, block parameters instead of phis, four passes, and nine registers.",
    desc="The Pyrel SSA intermediate representation: shape, opcodes, optimisation passes, linear-scan register allocation and eligibility rules.",
)


PAGES["embedding.html"] = page(
    "Embedding",
    """
<p>The compiler is also a library. <code>libpyrelcore.a</code> contains the whole runtime —
lexer, parser, resolver, interpreter, VM — so a C program can run Pyrel source without
spawning a process.</p>

<h2>The whole API</h2>

<pre><code>typedef struct PyrelRuntime PyrelRuntime;

PyrelRuntime *pyrel_new(void);
int  pyrel_run_source(PyrelRuntime *rt, const char *source, const char *name);
int  pyrel_run_file(PyrelRuntime *rt, const char *path);
void pyrel_free(PyrelRuntime *rt);</code></pre>

<p>Four functions. <code>name</code> is what appears in diagnostics, so pass the filename
even when the source came from memory.</p>

<h2>A host program</h2>

<pre><code>#include &lt;stdio.h&gt;
#include "pyrel.h"

int main(void) {
    PyrelRuntime *rt = pyrel_new();
    int rc = pyrel_run_source(rt,
        "print(\\"embedded: \\" + str(6 * 7))\\n",
        "&lt;host&gt;");
    pyrel_free(rt);
    return rc;
}</code></pre>

<pre><code>cc host.c -I path/to/embed path/to/libpyrelcore.a -o host
./host
embedded: 42</code></pre>

<p>On Windows link <code>ws2_32</code> as well, because the runtime's HTTP client uses
sockets. On Linux and macOS add <code>-lm</code>.</p>

<h2>What a runtime owns</h2>

<p>Each <code>PyrelRuntime</code> owns its global cells, its class table and its frame
stack. The arena is process-wide and deliberately shared: it never shrinks, so giving each
runtime its own would not buy isolation, only fragmentation.</p>

<p>Two runtimes in one process are fine. They do not see each other's globals.</p>

<h2>Errors</h2>

<p>Runtime errors terminate the process — that is the language's design, not an embedding
limitation. A host that must survive a bad script has two options: run the script in a
child process, or validate it first.</p>

<pre><code>if (!pyrel_check_source(rt, source, name)) {
    /* diagnostics already printed */
}</code></pre>

<p>The checker runs lexer, parser and resolver and reports problems without executing
anything. It catches syntax errors, undefined reads, misplaced <code>break</code>, and
arity mistakes that the resolver can prove. It cannot catch a division by zero that depends
on input.</p>

<h2>Calling in</h2>

<p>There is no public API for calling one Pyrel function from C. The intended boundary is
the other way round: expose what you need as a builtin, or drive the whole program through
<code>pyrel_run_file</code>. Keeping that boundary narrow is what makes the runtime small
enough to be worth embedding.</p>
""",
    lede="Four functions, one static library, and an honest statement of where the boundary sits.",
    desc="Embedding Pyrel in a C program: the runtime API, linking, error handling and validation.",
)

def emit():
    for name, html in PAGES.items():
        write(name, html)
