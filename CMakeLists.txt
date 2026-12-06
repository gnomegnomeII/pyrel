cmake_minimum_required(VERSION 3.16)
project(pyrel C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT MSVC)
  add_compile_options(-Wall -Wextra)
endif()

if(WIN32)
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -static")
endif()

file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/src" PYREL_SRC_DIR_CMAKE)

set(PYREL_CORE_SOURCES
  src/util.c
  src/crtshim.c
  src/runtime.c
  src/regions.c
  src/lexer.c
  src/ast.c
  src/parser.c
  src/resolver.c
  src/interp.c
  src/pyasm.c
  src/pylink.c
  src/emit.c
  src/codegen.c
  src/fastgen.c
  src/ir.c
  src/irgen.c
  src/ira.c
  src/iremit.c
  src/http.c
  src/json.c
  src/osmod.c
  src/regex.c
  src/csvmod.c
  src/format.c
  src/analyze.c
  src/hashmod.c
  src/mathx.c
  src/server.c
  src/pathmod.c
  src/parallel.c
  src/clockns.c
  src/ffi.c
  src/errwrite.c
  src/vm.c
  src/embed.c
  src/driver.c
)

add_library(pyrelcore STATIC ${PYREL_CORE_SOURCES})
target_include_directories(pyrelcore PUBLIC src embed)

if(WIN32)
  set(PYREL_EXE_SUFFIX ".exe")
  set(PYREL_MACOS_FLAG 0)
else()
  set(PYREL_EXE_SUFFIX "")
  if(APPLE)
    set(PYREL_MACOS_FLAG 1)
    set(PYREL_EXE_SUFFIX ".out")
  else()
    set(PYREL_MACOS_FLAG 0)
  endif()
endif()

target_compile_definitions(pyrelcore PUBLIC
  PYREL_SRC_DIR="${PYREL_SRC_DIR_CMAKE}"
  PYREL_PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  PYREL_CC="${CMAKE_C_COMPILER}"
  PYREL_EXE_SUFFIX="${PYREL_EXE_SUFFIX}"
  PYREL_MACOS=${PYREL_MACOS_FLAG}
)

if(WIN32)
  target_link_libraries(pyrelcore PUBLIC ws2_32)
else()
  target_link_libraries(pyrelcore PUBLIC ${CMAKE_DL_LIBS})
endif()

add_executable(pyrel src/main.c)
target_link_libraries(pyrel PRIVATE pyrelcore)
target_compile_definitions(pyrel PRIVATE
  PYREL_CC="${CMAKE_C_COMPILER}"
  PYREL_EXE_SUFFIX="${PYREL_EXE_SUFFIX}"
  PYREL_LIB="$<TARGET_FILE:pyrelcore>"
)

install(TARGETS pyrel pyrelcore RUNTIME DESTINATION bin ARCHIVE DESTINATION lib)
install(FILES embed/pyrel.h DESTINATION include)
install(DIRECTORY stdlib DESTINATION share/pyrel)
install(FILES tools/pyrelm.py DESTINATION bin)
install(PROGRAMS tools/pyrelm tools/pyrelm.cmd DESTINATION bin)
install(FILES tools/agc.py DESTINATION bin)
install(PROGRAMS tools/pyrel-gpu tools/pyrel-gpu.cmd DESTINATION bin)

enable_testing()
add_test(NAME language COMMAND ${CMAKE_COMMAND} -E echo "run pyrel test")
