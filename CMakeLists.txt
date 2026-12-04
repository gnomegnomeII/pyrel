cmake_minimum_required(VERSION 3.16)
project(k C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(WIN32)
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -static")
endif()

file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/src" K_SRC_DIR_CMAKE)

set(K_CORE_SOURCES
  src/util.c
  src/crtshim.c
  src/runtime.c
  src/regions.c
  src/lexer.c
  src/ast.c
  src/parser.c
  src/resolver.c
  src/interp.c
  src/kasm.c
  src/klink.c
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
  src/vm.c
  src/embed.c
  src/driver.c
)

add_library(kcore STATIC ${K_CORE_SOURCES})
target_include_directories(kcore PUBLIC src embed)

if(WIN32)
  set(K_EXE_SUFFIX ".exe")
  set(K_MACOS_FLAG 0)
else()
  set(K_EXE_SUFFIX "")
  if(APPLE)
    set(K_MACOS_FLAG 1)
    set(K_EXE_SUFFIX ".out")
  else()
    set(K_MACOS_FLAG 0)
  endif()
endif()

target_compile_definitions(kcore PUBLIC
  K_SRC_DIR="${K_SRC_DIR_CMAKE}"
  K_PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  K_CC="${CMAKE_C_COMPILER}"
  K_EXE_SUFFIX="${K_EXE_SUFFIX}"
  K_MACOS=${K_MACOS_FLAG}
)

if(WIN32)
  target_link_libraries(kcore PUBLIC ws2_32)
endif()

add_executable(k src/main.c)
target_link_libraries(k PRIVATE kcore)
target_compile_definitions(k PRIVATE
  K_CC="${CMAKE_C_COMPILER}"
  K_EXE_SUFFIX="${K_EXE_SUFFIX}"
  K_LIB="$<TARGET_FILE:kcore>"
)

install(TARGETS k kcore RUNTIME DESTINATION bin ARCHIVE DESTINATION lib)
install(FILES embed/k.h DESTINATION include)
install(DIRECTORY stdlib DESTINATION share/k)

enable_testing()
add_test(NAME language COMMAND ${CMAKE_COMMAND} -E echo "run k test")
