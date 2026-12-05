" Vim syntax file for Pyrel (.pyl).
" Language: Pyrel
" Maintainer: the Pyrel bench

if exists('b:current_syntax')
  finish
endif

let s:cpo_save = &cpo
set cpo&vim

syn case match

" Todo and comments come early; strings later override them inside quotes.
syn keyword pyrelTodo contained TODO FIXME NOTE BUG HACK
syn match pyrelComment "#.*$" contains=pyrelTodo,@Spell

" Strings. The backreference keeps ' and " in one region definition.
syn match pyrelEscape contained +\\[abfnrtv'"\\]+
syn match pyrelEscape contained +\\\o\{1,3}+
syn match pyrelEscape contained +\x\x\{2}+
syn region pyrelString matchgroup=pyrelQuotes
      \ start=+\z(['"]\)+ end="\z1" skip="\\\\\|\\\z1"
      \ contains=pyrelEscape,@Spell

" Reserved words from lexer.c.
syn keyword pyrelStatement as assert break continue lambda pass return
syn keyword pyrelStatement struct enum nextgroup=pyrelDefName skipwhite
syn keyword pyrelStatement def class nextgroup=pyrelDefName skipwhite
syn keyword pyrelConditional if elif else
syn keyword pyrelRepeat for while in
syn keyword pyrelOperator and or not
syn keyword pyrelBoolean True False true false
syn keyword pyrelConstant None null nil
syn keyword pyrelStatement new public private final static
syn keyword pyrelStatement unless until require end
syn keyword pyrelInclude from import
syn keyword pyrelSelf self

" Names introduced by def and class, and names followed by a call paren.
syn match pyrelDefName contained '\h\w*' display
syn match pyrelFunctionCall '\<[A-Za-z_]\w*\(\s*(\)\@=' display

" Builtins and module functions registered by the runtime.
syn keyword pyrelBuiltin print input len range str int float type abs min max sum
syn keyword pyrelBuiltin assert map filter reduce enumerate zip sorted reversed
syn keyword pyrelBuiltin join split format hex hash crc32 rand seed exp log sqrt
syn keyword pyrelBuiltin pow floor ceil round gcd lcm clamp lerp hypot sign
syn keyword pyrelBuiltin degrees radians nanos now ticks exit buffer bytes
syn keyword pyrelBuiltin frombytes all any first last count orderby select
syn keyword pyrelBuiltin where workers set_workers append pop clear reverse

syn keyword pyrelBuiltin read_file write_file append_file file_exists
syn keyword pyrelBuiltin json_parse json_stringify
syn keyword pyrelBuiltin regex_match regex_find
syn keyword pyrelBuiltin csv_parse csv_stringify
syn keyword pyrelBuiltin os_cwd os_chdir os_getenv os_system os_list_dir
syn keyword pyrelBuiltin os_remove os_sleep
syn keyword pyrelBuiltin path_absolute path_basename path_dirname path_extname
syn keyword pyrelBuiltin path_isdir path_join

syn keyword pyrelBuiltin http_get http_post http_request http_server urlencode
syn keyword pyrelBuiltin ffi_open ffi_libc ffi_sym ffi_call ffi_call64
syn keyword pyrelBuiltin ok err is_ok is_err unwrap unwrap_err
syn keyword pyrelBuiltin super isinstance bool select
syn keyword pyrelBuiltin __import__ __import_star__ delete get keys values lower upper strip for_each

" Numbers: hex first, then floats, then plain integers.
syn match pyrelNumber '\<0[xX]\x\+\>'
syn match pyrelFloat '\<\d\+\.\d*\([eE][-+]\?\d\+\)\?\>'
syn match pyrelFloat '\<\.\d\+\([eE][-+]\?\d\+\)\?\>'
syn match pyrelFloat '\<\d\+[eE][-+]\?\d\+\>'
syn match pyrelNumber '\<\d\+\>'

" Punctuation that carries weight in Pyrel source.
syn match pyrelOperator '[+*/%<>=!-]\+'
syn match pyrelOperator ':'
syn match pyrelDelimiter '[\[\](){}.,;]'

" Keep highlighting sane after a long string or comment.
syn sync match pyrelSync grouphere NONE '^\s*\(def\|class\)\s\+\h\w*\s*[(:]'

hi def link pyrelComment Comment
hi def link pyrelTodo Todo
hi def link pyrelString String
hi def link pyrelQuotes String
hi def link pyrelEscape Special
hi def link pyrelStatement Statement
hi def link pyrelConditional Conditional
hi def link pyrelRepeat Repeat
hi def link pyrelOperator Operator
hi def link pyrelBoolean Boolean
hi def link pyrelConstant Constant
hi def link pyrelInclude Include
hi def link pyrelSelf Identifier
hi def link pyrelDefName Function
hi def link pyrelFunctionCall Function
hi def link pyrelBuiltin Function
hi def link pyrelNumber Number
hi def link pyrelFloat Float
hi def link pyrelDelimiter Delimiter

let b:current_syntax = 'pyrel'

let &cpo = s:cpo_save
unlet s:cpo_save
