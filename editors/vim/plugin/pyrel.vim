" Global commands for working on the current Pyrel buffer.
if exists('g:loaded_pyrel')
  finish
endif
let g:loaded_pyrel = 1

command! -bar PyrelCheck call pyrel#check()
command! -bar PyrelRun call pyrel#run(0)
command! -bar PyrelRunInterp call pyrel#run(1)
command! -bang -bar PyrelBuild call pyrel#build(<bang>0)
command! -bar PyrelIR call pyrel#ir()
command! -bar PyrelFmt call pyrel#fmt()
