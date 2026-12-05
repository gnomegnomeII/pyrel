# Pyrel for Vim

Vim 8+ support for `.pyl` files: file detection, syntax highlighting,
indentation, compiler diagnostics and build/run commands.

## Install

With Vim packages, copy or link this `editors/vim` directory into
`~/.vim/pack/pyrel/start/pyrel`. With a plugin manager, add the Pyrel
repository and point its runtime path at `editors/vim`.

Then generate help tags so `:help pyrel` works:

```vim
:helptags ~/.vim/pack/pyrel/start/pyrel/doc
```

## What you get

- `ftdetect/pyrel.vim` detects `*.pyl` and `*.pyrel`.
- `syntax/pyrel.vim` colors keywords, builtins, strings with escapes,
  comments, numbers, operators, definitions and call sites.
- `indent/pyrel.vim` indents after a colon, dedents `elif` and `else`, and
  continues lines inside open brackets.
- `ftplugin/pyrel.vim` sets four-space indentation, `commentstring` and
  quickfix-compatible diagnostics.
- `compiler/pyrel.vim` provides `:compiler pyrel` for `:make`.
- `plugin/pyrel.vim` and `autoload/pyrel.vim` provide the commands below.

## Commands

| command | action |
| --- | --- |
| `:PyrelCheck` | `pyrel check` with diagnostics in the quickfix list |
| `:PyrelRun` | run the current file with the native backend |
| `:PyrelRunInterp` | run it with the reference interpreter |
| `:PyrelBuild` | build an executable next to the source |
| `:PyrelBuild!` | ask for the output path |
| `:PyrelIR` | print the IR for eligible functions |
| `:PyrelFmt` | print a formatted copy |

Leader mappings: `<leader>pc`, `<leader>pr`, `<leader>pR`, `<leader>pb`,
`<leader>pi`, `<leader>pf`.

## Options

```vim
let g:pyrel_executable = '/path/to/pyrel'
let b:pyrel_backend = 'vm'
let b:pyrel_output = 'bin/hello.exe'
```

Buffer options are local to the current `.pyl` file.
