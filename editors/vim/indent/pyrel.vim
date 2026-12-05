" Indentation for Pyrel. Blocks are introduced by a trailing colon.
if exists('b:did_indent')
  finish
endif
let b:did_indent = 1

setlocal indentexpr=GetPyrelIndent()
setlocal indentkeys+==elif,==else,0)

if exists('*GetPyrelIndent')
  finish
endif

function! s:PyrelBracketDelta(line) abort
  let l:s = substitute(a:line, '#.*$', '', '')
  let l:open = len(substitute(l:s, '[^([{]', '', 'g'))
  let l:close = len(substitute(l:s, '[^)]}]', '', 'g'))
  return l:open - l:close
endfunction

function! GetPyrelIndent() abort
  let l:sw = exists('*shiftwidth') ? shiftwidth() : &sw
  if l:sw <= 0
    let l:sw = 4
  endif

  let l:lnum = prevnonblank(v:lnum - 1)
  if l:lnum == 0
    return 0
  endif

  let l:prev = getline(l:lnum)
  let l:cur = getline(v:lnum)
  let l:ind = indent(l:lnum)
  let l:delta = s:PyrelBracketDelta(l:prev)

  if l:delta > 0
    return l:ind + l:delta * l:sw
  endif

  if l:prev =~ ':\s*\(#.*\)\?$'
    let l:ind += l:sw
  endif

  if l:cur =~ '^\s*\(elif\|else\)\>'
    let l:ind -= l:sw
  endif

  return l:ind < 0 ? 0 : l:ind
endfunction
