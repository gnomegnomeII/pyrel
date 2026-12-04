# k low-level IR

The native backend lowers eligible functions through a flat SSA IR before
emitting assembly. The IR is internal; `pyrel ir <file.pyl>` prints it.

## Shape

- Functions own three arenas: blocks, instructions (`InstId`, `u32`), and values
  (`u32`, flat across the function). Nothing is pointer-linked.
- A function is a list of basic blocks. Each block has a terminator
  (`jmp`, `br`, `ret`) and an ordered instruction list.
- Values are the unit of data flow. There are no local variable slots in the IR:
  a slot from the source language becomes an SSA value, and slots that are
  written inside a branch or loop are merged through **block parameters**.
- Block parameters replace phi nodes. A jump carries one argument per parameter
  of the target block, so the value flowing along every edge is explicit.
- Jump arguments live in a per-function pool (`jargs`); the terminator stores the
  pool offset in `imm`. `br` packs the true and false offsets into the high and
  low 32 bits.

## Opcodes

| group | ops |
| --- | --- |
| constants | `const.i64` |
| arithmetic | `add`, `sub`, `mul`, `div`, `mod`, `neg` |
| bitwise | `and`, `or`, `xor`, `not`, `shl`, `shr` |
| compare | `cmp.<cc>` for `eq ne lt le gt ge` |
| calls | `call fn<id>` (up to 4 arguments) |
| control | `jmp`, `br`, `ret` |
| placeholders | `copy` |

All values are `i64`. Floats, strings, lists and everything else stay behind the
generic path; the IR only covers integer and boolean functions.

## Pipeline

```
AST -> lower -> const fold -> DCE -> prune -> inline -> fold -> DCE -> prune
    -> linear scan -> assembly
```

- **Lower** builds SSA directly from the AST. `if` produces a join block with one
  parameter per written slot. `while` puts every slot written in the body on the
  header and exit blocks; `break` and `continue` jump to those blocks with the
  current values, so all exits agree on shape.
- **Fold** evaluates pure instructions with constant operands in place.
- **DCE** counts uses (including jump arguments), then compacts the instruction
  arena and remaps every operand.
- **Prune** empties unreachable blocks without renumbering.
- **Inline** is leaf-only: a callee with no `call` is cloned into the caller,
  the call site is split into a continuation block with a single result
  parameter, and growth is capped at 4000 instructions.

## Register allocation

Linear scan over a fixed register file of nine: `rsi rdi r8 r9` caller-saved and
`rbx r12 r13 r14 r15` callee-saved. Values live across a call are assigned a
callee-saved register or a stack slot. Intervals are not split.

## Eligibility

A function enters the IR when it is a top-level definition, its name is unique
and never reassigned, it takes at most four parameters, every slot it mentions is
int or bool, and every function it calls is also eligible. Every function still
gets a generic `PYREL_gen_<id>` body, which is the wrapper's fallback for arguments
that fail the boxed-int check at runtime.
