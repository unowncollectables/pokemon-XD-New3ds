# The one build file for the whole tree. Every part of the port is added here,
# so that everything on main is compiled and tested together.
cmake_minimum_required(VERSION 3.20)
project(xd_new3ds LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra -Werror "$<$<COMPILE_LANGUAGE:CXX>:-Wshadow;-fno-rtti>")

# ---- The port -------------------------------------------------------------
# Everything that needs no 3DS header, for the PC and the 3DS alike.
add_library(xd_port STATIC
  platform/n3ds/gx/tex_cache.cpp
  platform/n3ds/gx/tex_convert.cpp
  platform/n3ds/gx/tex_etc1.cpp
  platform/n3ds/gx/tex_gx_decode.cpp
  platform/n3ds/gx/tex_key.cpp
  platform/n3ds/gx/tex_miss.cpp
  platform/n3ds/gx/tex_pack.cpp
  platform/n3ds/gx/tex_pica.cpp
  platform/n3ds/gx/tex_types.cpp)
target_include_directories(xd_port PUBLIC platform/n3ds/gx)

if(NINTENDO_3DS)
  # With devkitPro's 3DS toolchain file. Not yet tried with the real compiler.
  target_sources(xd_port PRIVATE
    platform/n3ds/gx/tex_citro3d.cpp)
  return()
endif()

# ---- PC programs and tests ------------------------------------------------
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  # The tests run with memory and undefined-behavior checking.
  set(XD_CHECKS -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  target_compile_options(xd_port PUBLIC ${XD_CHECKS})
  target_link_options(xd_port PUBLIC ${XD_CHECKS})
endif()

enable_testing()
find_package(Threads REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND ${Python3_EXECUTABLE} -c "import numpy"
  RESULT_VARIABLE XD_NO_NUMPY OUTPUT_QUIET ERROR_QUIET)
if(XD_NO_NUMPY)
  message(FATAL_ERROR "The tests need Python's numpy (on Debian or Ubuntu: python3-numpy).")
endif()

# Repository rules: nothing from the game, no archives, no build output.
add_test(NAME repo_contents
  COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tools/check_repo.py --history)
add_test(NAME repo_check_itself
  COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/repo/test_check_repo.py)

# Textures
add_library(xd_find_textures STATIC tools/xd_texconv/find_textures.cpp)
target_include_directories(xd_find_textures PUBLIC tools/xd_texconv)
target_link_libraries(xd_find_textures PUBLIC xd_port)

add_executable(xd_texconv tools/xd_texconv/main.cpp)
target_link_libraries(xd_texconv PRIVATE xd_find_textures Threads::Threads)

add_library(texture_samples STATIC tests/textures/gen_images.cpp)
target_include_directories(texture_samples PUBLIC tests/textures)
target_link_libraries(texture_samples PUBLIC xd_port)

add_executable(test_textures tests/textures/test_textures.cpp)
target_link_libraries(test_textures PRIVATE texture_samples)
add_executable(test_texconv tests/textures/test_tool.cpp)
target_link_libraries(test_texconv PRIVATE texture_samples xd_find_textures)
add_executable(bench_textures tests/textures/bench.cpp)
target_link_libraries(bench_textures PRIVATE texture_samples)

foreach(part RANGE 6)
  add_test(NAME textures_${part} COMMAND test_textures --part ${part} 7)
endforeach()
add_test(NAME texture_tool COMMAND test_texconv)
set(XD_TEXTURE_DUMP ${PROJECT_BINARY_DIR}/texture-dump)
file(MAKE_DIRECTORY ${XD_TEXTURE_DUMP})
add_test(NAME textures_dump COMMAND test_textures --dump ${XD_TEXTURE_DUMP})
add_test(NAME textures_second_decoder COMMAND Python3::Interpreter
  ${PROJECT_SOURCE_DIR}/tests/textures/check_decoder.py ${XD_TEXTURE_DUMP})
set_tests_properties(textures_dump PROPERTIES FIXTURES_SETUP texture_dump)
set_tests_properties(textures_second_decoder PROPERTIES FIXTURES_REQUIRED texture_dump)
