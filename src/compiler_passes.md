# High-impact compiler passes

Notes on the passes that do the heavy lifting once a program is in SSA form,
and on the runtime tricks that matter when code runs on a VM. This is a map of
the field, not a claim that Pyrel implements all of it. The last section says
exactly which pieces this tree actually uses.

## 1. High-impact passes once in SSA form

### Inlining, with a size and hotness cost model

Often the single biggest win. Inlining does more than remove call overhead: it
exposes constants, types and non-escaping objects to every pass that runs
after it. A good cost model weighs code growth against how often the callee is
called, so hot code gets cloned and cold code stays out of the way.

### Sparse Conditional Constant Propagation (SCCP)

Folds constants and deletes unreachable branches in one linear pass over SSA.
Because every value has one definition, the pass can propagate a constant along
the edge that is actually live and leave the dead edge alone.

### Global Value Numbering (GVN)

Finds expressions that compute the same value across basic blocks and removes
the redundant ones. Two additions that reach the same result at different
points in the graph only need to be computed once.

### Loop-Invariant Code Motion (LICM)

Hoists a computation whose inputs do not change inside a loop so it runs once
before the loop starts instead of once per iteration.

### Devirtualization and monomorphization

For generics or interfaces, monomorphization specializes code per concrete
type, the way Rust and C++ do. Dynamic dispatch disappears, at the cost of
compile time and binary size. Devirtualization does a narrower version of this
when a call target can be proven to be unique.

## 2. Register allocation and instruction selection

Mapping unbounded SSA values onto a finite register file changes both runtime
speed and compile time.

### Linear scan register allocation

Runs in `O(n)` time and produces surprisingly good code. It is the standard
choice when compile time matters, as in Go and many JITs.

### Graph coloring

Chaitin-Briggs style iterated register coalescing models interference as a
graph coloring problem. It squeezes more performance out of register-heavy
loops, but compiles more slowly. GCC and LLVM use variants of this.

### Bottom-up rewrite systems and e-graphs

BURG-style rewrite systems and e-graphs handle instruction selection: mapping
IR operations onto target instructions, addressing modes and SIMD forms.

## 3. Bytecode VMs and JIT runtimes

When code runs on a VM or is dynamically typed, CPU cache behavior and branch
prediction dominate.

### Direct-threaded dispatch

Computed goto or tail-call dispatch replaces the giant interpreter switch with
indirect jumps or guaranteed tail calls. The branch predictor then keeps a
separate history per opcode. Reported speedups for interpreters are in the
20-50% range.

### NaN-boxing and pointer tagging

Packing small integers, booleans, floats and heap pointers into one 64-bit word
avoids a heap allocation for primitive values. NaN-boxing uses unused float bit
patterns; pointer tagging uses low bits of a pointer-aligned word.

### Inline caching

A polymorphic inline cache remembers the memory offset or method target at a
call site, so a dynamic property lookup runs at close to static speed once the
shape has been seen before.

### Copy-and-patch JIT

Stitches precompiled machine-code templates together at runtime. It compiles
orders of magnitude faster than LLVM while beating an interpreter by 5-10x;
CPython has an experimental JIT built this way.

### Generational copying GC

Cheney's algorithm gives short-lived objects a bump-pointer nursery, and a
concurrent tri-color mark-sweep collector handles the old generation. The
result is near-zero allocation cost and no long stop-the-world sweeps, for
runtimes that choose to use garbage collection at all.

## Where Pyrel stands

The notes above describe techniques, not promises about this tree. Here is the
honest mapping:

| technique | in Pyrel | what actually happens |
| --- | --- | --- |
| Inlining | partially | Leaf-only cloning with a 4000-instruction growth cap. No hotness model. |
| SCCP | no | Constant folding in place plus dead-code elimination and unreachable-block pruning. |
| GVN | no | No global value numbering pass. |
| LICM | no | Loop-invariant expressions are not hoisted. |
| Devirtualization / monomorphization | n/a | No generics or interfaces to devirtualize. |
| Linear scan | yes | Nine fixed registers, no interval splitting. |
| Graph coloring | no | Compile time is the priority. |
| BURG / e-graphs | no | The x86-64 emitter is hand-written Intel-syntax assembly. |
| Direct-threaded dispatch | no | The bytecode VM uses a `switch` loop. |
| Pointer tagging | yes | Values are tagged in 64 bits; small ints use `(v << 2) | 1`. Not NaN-boxing. |
| Inline caching | no | Property lookup resolves by name. |
| Copy-and-patch JIT | no | Native code is emitted and assembled ahead of time, not at runtime. |
| Generational GC | no | One arena reservation, lazy commits, nothing freed until exit. |

The numbers quoted above are reported figures for the techniques in general.
Only the measurements on the Performance page describe Pyrel itself.
