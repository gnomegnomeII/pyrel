" Autoloaded implementations of the Pyrel commands.

function! pyrel#bin() abort
  return get(g:, 'pyrel_executable', 'pyrel')
endfunction

function! pyrel#file() abort
  return fnameescape(expand('%:p'))
endfunction

function! pyrel#check() abort
  if empty(expand('%'))
    echohl WarningMsg
    echo 'Pyrel: the current buffer has no file'
    echohl None
    return
  endif
  let l:old = &l:makeprg
  try
    let &l:makeprg = substitute(pyrel#bin() . ' check %', ' ', '\\ ', 'g')
    make
  finally
    let &l:makeprg = l:old
  endtry
endfunction

function! pyrel#run(interp) abort
  let l:backend = a:interp ? 'interp' : get(b:, 'pyrel_backend', 'native')
  execute '!' . pyrel#bin() . ' run ' . pyrel#file() . ' --backend=' . l:backend
endfunction

function! pyrel#build(ask) abort
  let l:out = get(b:, 'pyrel_output', expand('%:r') . (has('win32') ? '.exe' : '.out'))
  if a:ask
    let l:out = input('Pyrel output: ', l:out)
  endif
  if empty(l:out)
    return
  endif
  execute '!' . pyrel#bin() . ' build ' . pyrel#file() . ' -o ' . fnameescape(l:out)
endfunction

function! pyrel#ir() abort
  execute '!' . pyrel#bin() . ' ir ' . pyrel#file()
endfunction

function! pyrel#fmt() abort
  execute '!' . pyrel#bin() . ' fmt ' . pyrel#file()
endfunction
