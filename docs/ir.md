# Inside Pyrel's IR

The native backend does not emit assembly straight from the syntax tree. It
first lowers eligible functions into a small SSA IR, runs a few passes over it,
and only then writes x86-64. The IR is internal, but `pyrel ir <file.pyl>`
prints it, which is the easiest way to see whether a function qualified.

## The shape of it

A function owns three flat arenas: blocks, instructions (`InstId`, a `u32`) and
values (`u32`, numbered across the whole function). Nothing is pointer-linked;
an instruction refers to another instruction or value by number. That keeps the
IR cheap to scan and cheap to throw away.

A function is a list of basic blocks. Each block has an ordered instruction
list and a terminator — `jmp`, `br` or `ret`. Values, not local slots, carry
data flow. A slot in the source becomes an SSA value, and a slot written inside
a branch or loop is merged through **block parameters** rather than phi nodes.
A jump carries one argument per parameter of the target block, so every edge
says exactly which value flows along it.

Jump arguments live in a per-function pool called `jargs`. A terminator stores
the pool offset in `imm`; `br` packs the true and false offsets into the high
and low 32 bits.

## Opcodes

| group | ops |
| --- | --- |
| constants | `const.i64` |
| arithmetic | `add`, `sub`, `mul`, `div`, `mod`, `neg` |
| bitwise | `and`, `or`, `xor`, `not`, `shl`, `shr` |
| compare | `cmp.<cc>` for `eq ne lt le gt ge` |
| calls | `call fn<id>` with up to four arguments |
| control | `jmp`, `br`, `ret` |
| placeholders | `copy` |

Everything is `i64`. Floats, strings, lists and the rest of the dynamic world
stay on the generic path. The IR exists for integer and boolean code.

## The pipeline

```
AST -> lower -> const fold -> DCE -> prune -> inline -> fold -> DCE -> prune
    -> linear scan -> assembly
```

Lowering builds SSA directly from the tree. An `if` produces a join block with
one parameter per slot that was written. A `while` puts every slot written in
the body onto the header and exit blocks, and `break` and `continue` jump to
those blocks carrying the current values. That is what makes every exit agree
on the block shape.

Folding evaluates instructions whose operands are constants, in place. DCE
counts uses — jump arguments included — then compacts the instruction arena
and remaps every operand. Prune empties unreachable blocks without renumbering
anything. Inlining is leaf-only: a callee with no `call` is cloned into the
caller, the call site becomes a continuation block with a single result
parameter, and total growth is capped at 4000 instructions.

## Registers

Linear scan works over a fixed file of nine registers: `rsi`, `rdi`, `r8` and
`r9` are caller-saved; `rbx`, `r12`, `r13`, `r14` and `r15` are callee-saved.
A value that lives across a call gets a callee-saved register or a stack slot.
Intervals are not split — if a value cannot be kept, it spills.

## Who gets in

A function enters the IR when it is a top-level definition, its name is unique
and never reassigned, it takes at most four parameters, every slot it mentions
is an int or a bool, and every function it calls is eligible too. This is a
conservative test: a function that misses it still runs, just through the
generic path.

Every function also gets a generic `PYREL_gen_<id>` body. The fast wrapper
checks that the incoming arguments are boxed integers and calls the IR version
when they are; otherwise it falls back to the generic body. A call site never
has to guess which path a function will take.
