" Compiler integration for :make in Pyrel buffers.
setlocal makeprg=pyrel\ check\ %
setlocal errorformat=%f:%l:%c:\ %m,%f:%l:\ %m,%-Gpyrel:%.%#
