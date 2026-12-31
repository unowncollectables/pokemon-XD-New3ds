# Stands in for devkitPro's 3DS toolchain file, so that the 3DS half of the root
# CMakeLists.txt can be tried on a PC with a general ARM compiler (the package
# gcc-arm-none-eabi and its C and C++ libraries). What comes out runs nowhere:
# there are no shaders in it and none of the 3DS's libraries.
#
# LIBCTRU and CITRO3D in the environment name the include folders of those two.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR armv6k)
set(NINTENDO_3DS ON)
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_CXX_COMPILER arm-none-eabi-g++)
set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
set(CMAKE_AR arm-none-eabi-ar)
set(CMAKE_NM arm-none-eabi-nm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(kind "-march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfpv2 -mtp=soft -Wno-psabi")
foreach(language C CXX ASM)
  set(CMAKE_${language}_FLAGS_INIT "${kind} -mword-relocations -ffunction-sections -D__3DS__ \
-isystem \"${CMAKE_CURRENT_LIST_DIR}/include\" -isystem \"$ENV{LIBCTRU}\" -isystem \"$ENV{CITRO3D}\"")
endforeach()
set(CMAKE_EXE_LINKER_FLAGS_INIT "${kind} -specs=nosys.specs")
# The 3DS's libraries are not there. What is missing for that is sorted out by check_program.py.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/empty)
file(WRITE ${CMAKE_BINARY_DIR}/empty/libctru.a "!<arch>\n")
file(WRITE ${CMAKE_BINARY_DIR}/empty/libcitro3d.a "!<arch>\n")
link_directories(${CMAKE_BINARY_DIR}/empty)

function(ctr_add_shader_library name)
  add_custom_target(${name})
endfunction()
function(dkp_add_embedded_binary_library library name)
  file(WRITE ${CMAKE_BINARY_DIR}/empty/${name}_shbin.h "#pragma once\n#include <stddef.h>\n#include <stdint.h>\n"
    "extern \"C\" const uint8_t ${name}_shbin[];\nstatic constexpr size_t ${name}_shbin_size = 4;\n")
  file(WRITE ${CMAKE_BINARY_DIR}/empty/${name}.c "const unsigned char ${name}_shbin[4] = {0};\n")
  add_library(${library} STATIC ${CMAKE_BINARY_DIR}/empty/${name}.c)
  target_include_directories(${library} INTERFACE ${CMAKE_BINARY_DIR}/empty)
endfunction()
function(ctr_create_3dsx target)
endfunction()
