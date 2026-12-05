" Buffer settings for Pyrel files.
if exists('b:did_ftplugin')
  finish
endif
let b:did_ftplugin = 1

setlocal commentstring=#\ %s
setlocal tabstop=4 shiftwidth=4 softtabstop=4 expandtab
setlocal foldmethod=indent
setlocal makeprg=pyrel\ check\ %
setlocal errorformat=%f:%l:%c:\ %m,%f:%l:\ %m,%-Gpyrel:%.%#

nnoremap <buffer> <silent> <leader>pc :PyrelCheck<CR>
nnoremap <buffer> <silent> <leader>pr :PyrelRun<CR>
nnoremap <buffer> <silent> <leader>pR :PyrelRunInterp<CR>
nnoremap <buffer> <silent> <leader>pb :PyrelBuild<CR>
nnoremap <buffer> <silent> <leader>pi :PyrelIR<CR>
nnoremap <buffer> <silent> <leader>pf :PyrelFmt<CR>

let b:undo_ftplugin = 'setlocal commentstring< tabstop< shiftwidth< softtabstop< '
      \ . 'expandtab< foldmethod< makeprg< errorformat<'
      \ . ' | nunmap <buffer> <leader>pc'
      \ . ' | nunmap <buffer> <leader>pr'
      \ . ' | nunmap <buffer> <leader>pR'
      \ . ' | nunmap <buffer> <leader>pb'
      \ . ' | nunmap <buffer> <leader>pi'
      \ . ' | nunmap <buffer> <leader>pf'
