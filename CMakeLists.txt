# The one build file for the whole tree. Every part of the port is added here,
# so that everything on main is compiled and tested together.
cmake_minimum_required(VERSION 3.20)
project(xd_new3ds LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra "$<$<COMPILE_LANGUAGE:CXX>:-Wshadow;-fno-rtti>")
if(NOT NINTENDO_3DS)
  # The 3DS's compiler is another version, with new warnings of its own.
  add_compile_options(-Werror)
else()
  # Stacks are small there. What is bigger belongs on the heap; tests/arm/check_program.py insists on it.
  add_compile_options(-Wframe-larger-than=2048)
endif()

# ---- The port -------------------------------------------------------------
# Everything that needs no 3DS header, for the PC and the 3DS alike.
add_library(xd_port STATIC
  platform/n3ds/audio/xd_adpcm.c
  platform/n3ds/audio/xd_music.c
  platform/n3ds/audio/xd_sound.c
  platform/n3ds/audio/xd_voice.c
  platform/n3ds/audio/xd_wave.c
  platform/n3ds/compat/xd_frsqrte.c
  platform/n3ds/compat/xd_fused.c
  platform/n3ds/compat/xd_kernels.c
  platform/n3ds/compat/xd_matrix.c
  platform/n3ds/gx/depth_map.cpp
  platform/n3ds/gx/geo_batch.cpp
  platform/n3ds/gx/geo_cp.cpp
  platform/n3ds/gx/geo_frontend.cpp
  platform/n3ds/gx/geo_mesh.cpp
  platform/n3ds/gx/geo_vertex.cpp
  platform/n3ds/gx/geo_xform.cpp
  platform/n3ds/gx/mat_fog.cpp
  platform/n3ds/gx/mat_light.cpp
  platform/n3ds/gx/mat_plan.cpp
  platform/n3ds/gx/mat_regs.cpp
  platform/n3ds/gx/mat_state.cpp
  platform/n3ds/gx/mat_warp.cpp
  platform/n3ds/gx/tex_cache.cpp
  platform/n3ds/gx/tex_convert.cpp
  platform/n3ds/gx/tex_etc1.cpp
  platform/n3ds/gx/tex_gx_decode.cpp
  platform/n3ds/gx/tex_key.cpp
  platform/n3ds/gx/tex_miss.cpp
  platform/n3ds/gx/tex_pack.cpp
  platform/n3ds/gx/tex_pica.cpp
  platform/n3ds/gx/tex_types.cpp)
target_include_directories(xd_port PUBLIC
  platform/n3ds/audio platform/n3ds/compat platform/n3ds/gx)
# Exact math counts on every step being rounded, so the compiler must not join them.
set_source_files_properties(platform/n3ds/compat/xd_fused.c platform/n3ds/compat/xd_kernels.c
  PROPERTIES COMPILE_OPTIONS -ffp-contract=off)

# What the game asks of the console's own software: threads, memory, time,
# screen refresh, controllers, disc, memory card. Its headers carry the names of
# the console's, so they stay out of the other parts' way.
add_library(xd_system STATIC
  platform/n3ds/ar/ar.c
  platform/n3ds/card/card.c
  platform/n3ds/card/card_fs.c
  platform/n3ds/card/xd_save.c
  platform/n3ds/card/xd_save_card.c
  platform/n3ds/card/xd_save_map.c
  platform/n3ds/compat/xd_missing.c
  platform/n3ds/compat/xd_runtime.c
  platform/n3ds/dvd/dol.c
  platform/n3ds/dvd/dol_map.c
  platform/n3ds/dvd/dvd.c
  platform/n3ds/dvd/xd_disc.c
  platform/n3ds/hooks/portxd_original.c
  platform/n3ds/os/gsthread.c
  platform/n3ds/os/os_misc.c
  platform/n3ds/os/os_prolog.c
  platform/n3ds/os/os_rel.c
  platform/n3ds/os/os_time.c
  platform/n3ds/os/xd_ctx.S
  platform/n3ds/os/xd_mem.c
  platform/n3ds/os/xd_progress.c
  platform/n3ds/os/xd_sched.c
  platform/n3ds/pad/pad.c
  platform/n3ds/pad/pad_core.c
  platform/n3ds/pad/xd_presses.c
  platform/n3ds/si/gba.c
  platform/n3ds/vi/vi.c)
target_include_directories(xd_system PUBLIC platform/n3ds/include)

# The game's data tables. Apart from the system layer, which calls it, because it
# needs the game's own table variables; as objects, because each needs the other.
add_library(xd_tables OBJECT platform/n3ds/tables/xd_tables.c)
target_link_libraries(xd_tables PUBLIC xd_system)

# Movies: the picture and sound decoder, and the step from there to the screen.
# In a build of the game these stand in for THPDec.cpp, THPAudio.cpp and THPDraw.cpp.
add_library(xd_movies STATIC
  platform/n3ds/movie/xd_movie_draw.c
  platform/n3ds/movie/xd_movie_game.c
  platform/n3ds/movie/xd_movie_screen.c
  platform/n3ds/movie/xd_thp_file.c
  platform/n3ds/movie/xd_thp_picture.c
  platform/n3ds/movie/xd_thp_sound.c)
target_include_directories(xd_movies PUBLIC platform/n3ds/movie)
target_link_libraries(xd_movies PUBLIC xd_port xd_system)

# The graphics on the 3DS: its start, the command player, and everything that ends
# in calls of the 3DS's libraries. The PC builds them for the simulated 3DS.
set(XD_SHADER ${PROJECT_SOURCE_DIR}/platform/n3ds/gx/geo.v.pica)
set(XD_LIGHT_SHADER ${PROJECT_SOURCE_DIR}/platform/n3ds/gx/mat_light.pica)
set(XD_JOINED_SHADER ${PROJECT_BINARY_DIR}/graphics.v.pica)
execute_process(COMMAND ${CMAKE_COMMAND} -DSHADER=${XD_SHADER} -DLIGHT=${XD_LIGHT_SHADER} -DOUT=${XD_JOINED_SHADER}
  -P ${PROJECT_SOURCE_DIR}/tools/join_shader.cmake COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${PROJECT_SOURCE_DIR}/tools/join_shader.cmake ${XD_SHADER} ${XD_LIGHT_SHADER})
set(XD_GRAPHICS_FILES
  platform/n3ds/gx/c3d_sent.cpp
  platform/n3ds/gx/cmd_room.cpp
  platform/n3ds/gx/geo_citro3d.cpp
  platform/n3ds/gx/gfx_start.cpp
  platform/n3ds/gx/gx_fifo.cpp
  platform/n3ds/gx/mat_citro3d.cpp
  platform/n3ds/gx/render.cpp
  platform/n3ds/gx/render_screen.cpp
  platform/n3ds/gx/tex_citro3d.cpp
  platform/n3ds/movie/xd_movie_gpu.cpp)

# Parts that need the game's own source or its sound library's. Neither is ours
# and neither is here: XD_DECOMP names a checkout of the decompilation outside
# this folder. It is only read; altered copies are written to the build folder.
set(XD_DECOMP "" CACHE PATH "Checkout of Pokemon-XD-Decomp")

if(XD_DECOMP)
  # The game's sound library on our mixer. xd_musyx.c takes the place of the files
  # that talk to the GameCube's hardware. Where the game changed one of the
  # library's files, its copy is used.
  set(XD_LIBRARY ${XD_DECOMP}/extern/musyx)
  file(GLOB_RECURSE XD_LIBRARY_FILES RELATIVE ${XD_LIBRARY}/src ${XD_LIBRARY}/src/musyx/runtime/*.c)
  list(FILTER XD_LIBRARY_FILES EXCLUDE REGEX
    "/(hw_dolphin|hw_dspctrl|dsp_import|hw_aramdma|hw_pc|hw_lib_dummy|profile)\\.c$")
  set(XD_SOUND_LIBRARY)
  foreach(file IN LISTS XD_LIBRARY_FILES)
    if(EXISTS ${XD_DECOMP}/src/${file})
      list(APPEND XD_SOUND_LIBRARY ${XD_DECOMP}/src/${file})
    else()
      list(APPEND XD_SOUND_LIBRARY ${XD_LIBRARY}/src/${file})
    endif()
  endforeach()
  if(NOT XD_SOUND_LIBRARY)
    message(FATAL_ERROR "XD_DECOMP has no sound library in extern/musyx: ${XD_DECOMP}")
  endif()
  set(XD_SOUND_LIBRARY_FLAGS
    -DMUSY_TARGET=MUSY_TARGET_DOLPHIN
    -DMUSY_VERSION_MAJOR=2 -DMUSY_VERSION_MINOR=0 -DMUSY_VERSION_PATCH=3
    -include ${PROJECT_SOURCE_DIR}/platform/n3ds/audio/xd_musyx_types.h
    -I${PROJECT_SOURCE_DIR}/platform/n3ds/audio
    -I${PROJECT_SOURCE_DIR}/platform/n3ds/include
    -isystem ${XD_LIBRARY}/include)
endif()

if(NINTENDO_3DS)
  # With devkitPro's 3DS toolchain file; tools/build-3ds.ps1 does it on Windows.
  target_sources(xd_port PRIVATE platform/n3ds/audio/xd_out_ndsp.c)
  target_sources(xd_system PRIVATE platform/n3ds/os/ctr/xd_host_ctr.c)
  target_sources(xd_movies PRIVATE
    platform/n3ds/movie/xd_movie_core2.c
    platform/n3ds/movie/xd_movie_y2r.c)
  # The program's start (main_ctr.c) sets the movies' helpers up.
  target_link_libraries(xd_system PUBLIC xd_movies)

  # The graphics. One shader draws everything; it is two files joined.
  ctr_add_shader_library(graphics ${XD_JOINED_SHADER})
  dkp_add_embedded_binary_library(graphics_shader graphics)
  add_library(xd_graphics STATIC ${XD_GRAPHICS_FILES} platform/n3ds/gx/gx_vertex_calls.c platform/n3ds/gx/gfx_ctr.cpp)
  target_link_libraries(xd_graphics PUBLIC xd_movies xd_port xd_system graphics_shader citro3d ctru m)
  if(XD_DECOMP)
    # Built from the player's own checkout, so only for the player's own use.
    # The game's files need enums of 4 bytes, and so does what they share.
    add_library(xd_sound_library STATIC platform/n3ds/audio/xd_musyx.c ${XD_SOUND_LIBRARY})
    target_compile_options(xd_sound_library PRIVATE ${XD_SOUND_LIBRARY_FLAGS} -fno-short-enums)
    set_source_files_properties(${XD_SOUND_LIBRARY} PROPERTIES COMPILE_OPTIONS
      "-w;-Wno-int-conversion;-Wno-implicit-function-declaration;-Wno-incompatible-pointer-types")
    target_link_libraries(xd_sound_library PUBLIC xd_port xd_system)

    # The game's graphics library, which turns its calls into commands. It writes
    # them to our rings instead of the GameCube's hardware (tools/fix_gx.py).
    if(NOT Python3_EXECUTABLE) # tools/build-3ds.ps1 names the one of Windows
      find_package(Python3 REQUIRED COMPONENTS Interpreter)
    endif()
    set(XD_GX_LIBRARY ${PROJECT_BINARY_DIR}/gx-library)
    execute_process(COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/fix_gx.py
      ${XD_DECOMP} ${XD_GX_LIBRARY} COMMAND_ERROR_IS_FATAL ANY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tools/fix_gx.py)
    file(GLOB XD_GX_LIBRARY_FILES ${XD_GX_LIBRARY}/*.c)
    add_library(xd_gx_library STATIC ${XD_GX_LIBRARY_FILES})
    target_include_directories(xd_gx_library PRIVATE platform/n3ds/gx/library platform/n3ds/include ${XD_DECOMP}/include)
    target_compile_options(xd_gx_library PRIVATE -w -Wno-incompatible-pointer-types -Wno-int-conversion
      -Wno-implicit-function-declaration -fno-short-enums -fno-strict-aliasing -fwrapv
      -include ${PROJECT_SOURCE_DIR}/platform/n3ds/gx/library/xd_gx_library.h)
    target_link_libraries(xd_gx_library PUBLIC xd_graphics)

    # The game itself. Changed copies of its files are made in the build folder;
    # the checkout is only read (tools/game_files.py, which knows the flags too).
    set(XD_GAME ${PROJECT_BINARY_DIR}/game)
    execute_process(COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/game_files.py
      ${XD_DECOMP} ${XD_GAME} COMMAND_ERROR_IS_FATAL ANY)
    foreach(tool game_files fix_32bit fix_unaligned fix_movies fix_drawing fix_startup)
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tools/${tool}.py)
    endforeach()
    include(${XD_GAME}/game-files.cmake)
    set(XD_GAME_SOURCES ${XD_GAME_C_FILES} ${XD_GAME_CXX_FILES})
    set(XD_HSD_SOURCES ${XD_GAME_HSD_FILES})
    list(REMOVE_ITEM XD_GAME_SOURCES ${XD_HSD_SOURCES})
    list(TRANSFORM XD_GAME_SOURCES PREPEND ${XD_GAME}/src/)
    list(TRANSFORM XD_HSD_SOURCES PREPEND ${XD_GAME}/src/)
    list(TRANSFORM XD_GAME_C_FILES PREPEND ${XD_GAME}/src/)
    set_source_files_properties(${XD_GAME_C_FILES} PROPERTIES LANGUAGE C)
    set(number 0)
    foreach(file IN LISTS XD_GAME_ONE_FILE)
      set_source_files_properties(${XD_GAME}/src/${file} PROPERTIES COMPILE_OPTIONS "${XD_GAME_ONE_FILE_${number}}")
      math(EXPR number "${number} + 1")
    endforeach()
    set(XD_GAME_INCLUDES ${PROJECT_SOURCE_DIR}/platform/n3ds/include ${PROJECT_SOURCE_DIR}/platform/n3ds/movie
      ${XD_GAME}/include)
    # Some files need the headers of the older library it is built on, before all others.
    add_library(xd_game_hsd OBJECT ${XD_HSD_SOURCES})
    target_include_directories(xd_game_hsd PRIVATE ${XD_GAME}/headers ${XD_GAME}/include/hsd_ref ${XD_GAME_INCLUDES})
    add_library(xd_game STATIC ${XD_GAME_SOURCES} $<TARGET_OBJECTS:xd_game_hsd>)
    target_include_directories(xd_game PRIVATE ${XD_GAME_INCLUDES})
    foreach(part xd_game xd_game_hsd)
      set_target_properties(${part} PROPERTIES C_EXTENSIONS ON CXX_EXTENSIONS ON CXX_STANDARD 20)
      target_compile_options(${part} PRIVATE ${XD_GAME_FLAGS}
        "$<$<COMPILE_LANGUAGE:C>:${XD_GAME_C_FLAGS}>" "$<$<COMPILE_LANGUAGE:CXX>:${XD_GAME_CXX_FLAGS}>")
      foreach(header IN LISTS XD_GAME_FORCED_HEADERS)
        target_compile_options(${part} PRIVATE "SHELL:-include \"${PROJECT_SOURCE_DIR}/platform/n3ds/include/${header}\"")
      endforeach()
    endforeach()

    # The list that ties the addresses in the player's main.dol to this build.
    set(XD_ADDRESSES ${PROJECT_BINARY_DIR}/xd_dol_map.s)
    add_custom_command(OUTPUT ${XD_ADDRESSES}
      COMMAND ${CMAKE_NM} $<TARGET_FILE:xd_game> > game-names.txt
      COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/gen_dol_map.py
        --symbols ${XD_DECOMP}/config/GXXE01/symbols.txt --source ${XD_GAME}/src --nm game-names.txt --out ${XD_ADDRESSES}
      WORKING_DIRECTORY ${PROJECT_BINARY_DIR}
      DEPENDS xd_game ${PROJECT_SOURCE_DIR}/tools/gen_dol_map.py VERBATIM)

    # Everything in one program. All of the game's files go in, as in the tests:
    # its disc files point at functions that no other function calls.
    add_executable(pokemon_xd platform/n3ds/os/ctr/main_ctr.c ${XD_ADDRESSES})
    add_dependencies(pokemon_xd xd_game)
    target_link_libraries(pokemon_xd PRIVATE
      -Wl,--whole-archive $<TARGET_FILE:xd_game> -Wl,--no-whole-archive
      xd_sound_library xd_gx_library xd_graphics xd_movies xd_tables xd_system xd_port)
    # libctru has enums of 1 byte. None goes from there to the game.
    target_link_options(pokemon_xd PRIVATE -Wl,--no-enum-size-warning -Wl,-Map,pokemon_xd.map)
    ctr_create_3dsx(pokemon_xd)
  endif()

  # Draws the game's fixed color set-ups with made-up colors and checks the pixels.
  ctr_add_shader_library(setups_v tests/materials/n3ds/setups.v.pica)
  dkp_add_embedded_binary_library(setups_shader setups_v)
  add_executable(material_setups tests/materials/n3ds/main.cpp platform/n3ds/gx/mat_citro3d.cpp platform/n3ds/gx/c3d_sent.cpp)
  target_link_libraries(material_setups PRIVATE xd_port setups_shader citro3d ctru m)
  ctr_create_3dsx(material_setups)

  # Draws a made-up room through the whole renderer and checks its pictures.
  add_executable(graphics_test tests/screen/n3ds/main.cpp tests/textures/gen_images.cpp)
  target_include_directories(graphics_test PRIVATE tests/geo tests/materials tests/textures)
  target_link_libraries(graphics_test PRIVATE xd_graphics)
  ctr_create_3dsx(graphics_test)
  return()
endif()

# ---- PC programs and tests ------------------------------------------------
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  # The tests run with memory and undefined-behavior checking.
  set(XD_CHECKS -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  foreach(part xd_port xd_system xd_tables xd_movies)
    target_compile_options(${part} PUBLIC ${XD_CHECKS})
    target_link_options(${part} PUBLIC ${XD_CHECKS})
  endforeach()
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

# The 3DS half of this file, with a general ARM compiler: does everything compile,
# and is every name there that isn't libctru's or citro3d's? Nothing is run.
find_program(XD_ARM_GCC arm-none-eabi-gcc)
find_program(XD_ARM_LINUX_GXX arm-linux-gnueabihf-g++)
find_program(XD_QEMU_ARM qemu-arm)
if(XD_ARM_GCC AND DEFINED ENV{LIBCTRU} AND DEFINED ENV{CITRO3D})
  add_test(NAME n3ds_program_links COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/arm/check_program.py
    ${PROJECT_BINARY_DIR}/n3ds-check ${XD_DECOMP})
  set_tests_properties(n3ds_program_links PROPERTIES PROCESSORS 4)
endif()
# These tests again, as code for the 3DS's kind of processor
if(XD_ARM_LINUX_GXX AND XD_QEMU_ARM AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME arm11_tests COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/arm/run_tests.py
    ${PROJECT_BINARY_DIR}/arm11)
  set_tests_properties(arm11_tests PROPERTIES PROCESSORS 4)
endif()

# A missing standard header can go unseen with one compiler and stop another.
add_test(NAME repo_includes COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/repo/check_includes.py)
add_test(NAME repo_check_itself
  COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/repo/test_check_repo.py)

# Tests that run code on a small stack (tests/small_stack.h) switch to it with this.
set(XD_OTHER_STACKS platform/n3ds/os/xd_ctx.S)

# Textures
add_library(xd_find_textures STATIC tools/xd_texconv/find_textures.cpp)
target_include_directories(xd_find_textures PUBLIC tools/xd_texconv)
target_link_libraries(xd_find_textures PUBLIC xd_port)

add_executable(xd_texconv tools/xd_texconv/main.cpp)
target_link_libraries(xd_texconv PRIVATE xd_find_textures Threads::Threads)

add_library(texture_samples STATIC tests/textures/gen_images.cpp)
target_include_directories(texture_samples PUBLIC tests/textures)
target_link_libraries(texture_samples PUBLIC xd_port)

add_executable(test_textures tests/textures/test_textures.cpp ${XD_OTHER_STACKS})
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

# Geometry. The 3DS part is built against stand-ins for the 3DS libraries, and
# its draws run through a small model of the 3DS's vertex hardware.
add_library(geometry_rig STATIC
  platform/n3ds/gx/c3d_sent.cpp
  platform/n3ds/gx/cmd_room.cpp
  platform/n3ds/gx/geo_citro3d.cpp
  tests/geo/command_list.cpp
  tests/geo/pica_sim.cpp)
target_include_directories(geometry_rig PUBLIC tests/geo tests/mock3ds)
target_link_libraries(geometry_rig PUBLIC xd_port)

add_executable(test_geometry tests/geo/geo_test.cpp)
target_link_libraries(test_geometry PRIVATE geometry_rig)
add_test(NAME geometry COMMAND test_geometry ${XD_SHADER})

# Materials: colour stages, blending, lighting, fog and warps
add_library(material_state STATIC
  platform/n3ds/gx/c3d_sent.cpp
  platform/n3ds/gx/mat_citro3d.cpp
  tests/materials/mock_state.cpp)
target_include_directories(material_state PUBLIC tests/materials tests/mock3ds)
target_link_libraries(material_state PUBLIC xd_port)

add_executable(test_material_plans tests/materials/mat_unit_test.cpp ${XD_OTHER_STACKS})
target_link_libraries(test_material_plans PRIVATE xd_port)
add_executable(test_material_setups tests/materials/mat_setups_test.cpp)
target_link_libraries(test_material_setups PRIVATE xd_port)
add_executable(test_material_state tests/materials/mat_state_test.cpp)
target_link_libraries(test_material_state PRIVATE xd_port)
add_executable(test_material_citro3d tests/materials/mat_citro3d_test.cpp)
target_link_libraries(test_material_citro3d PRIVATE material_state)
add_test(NAME material_plans COMMAND test_material_plans)
add_test(NAME material_setups COMMAND test_material_setups)
add_test(NAME material_state COMMAND test_material_state
  ${PROJECT_SOURCE_DIR}/platform/n3ds/gx/mat_light.pica ${XD_SHADER})
add_test(NAME material_citro3d COMMAND test_material_citro3d)
# The 3DS program that checks these on the 3DS itself, here on a simulated one
add_executable(test_material_program tests/materials/n3ds/on_pc.cpp ${XD_OTHER_STACKS})
target_link_libraries(test_material_program PRIVATE material_state)
add_test(NAME material_program COMMAND test_material_program)
add_test(NAME material_program_notices COMMAND test_material_program spoil)

# Geometry and materials drawing together
add_executable(test_depth_fog tests/gx/depth_fog_test.cpp)
target_link_libraries(test_depth_fog PRIVATE geometry_rig material_state)
add_test(NAME depth_and_fog COMMAND test_depth_fog ${XD_SHADER})

# What the draws come to in the real citro3d, if its source is there, and in the stand-in for it
if(NOT CMAKE_CROSSCOMPILING)  # the script starts its own compiler, for a PC
  add_test(NAME chip_commands COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/commands/run_commands.py
    --out ${PROJECT_BINARY_DIR}/commands --shader ${XD_JOINED_SHADER})
  set_tests_properties(chip_commands PROPERTIES SKIP_RETURN_CODE 77)
endif()

# Whole pictures: from the game's drawing commands to the screen of a simulated 3DS,
# held against a software GameCube. The start-up, the command player and the system
# layer are the program's own; only the 3DS's libraries are stand-ins.
add_library(simulated_3ds STATIC
  ${XD_GRAPHICS_FILES}
  tests/geo/command_list.cpp
  tests/geo/pica_sim.cpp
  tests/screen/chip.cpp)
target_include_directories(simulated_3ds PUBLIC tests/geo tests/materials tests/screen tests/mock3ds)
target_link_libraries(simulated_3ds PUBLIC xd_movies texture_samples)
add_executable(test_pictures tests/screen/test_pictures.cpp)
target_link_libraries(test_pictures PRIVATE simulated_3ds)
foreach(part room special limits lists)
  add_test(NAME pictures_${part} COMMAND test_pictures ${XD_JOINED_SHADER} ${part})
endforeach()
foreach(set RANGE 7)
  add_test(NAME pictures_materials_${set} COMMAND test_pictures ${XD_JOINED_SHADER} materials ${set})
endforeach()
add_executable(test_frames tests/screen/test_frames.cpp tests/system/host_virtual.c tests/system/fake_disc.c)
target_link_libraries(test_frames PRIVATE simulated_3ds)
target_include_directories(test_frames PRIVATE tests/system)
target_link_options(test_frames PRIVATE -Wl,--wrap=xd_host_wait)
add_test(NAME pictures_frames COMMAND test_frames ${XD_JOINED_SHADER})
add_executable(test_room_program tests/screen/n3ds/on_pc.cpp)
target_link_libraries(test_room_program PRIVATE simulated_3ds)
add_test(NAME pictures_room_program COMMAND test_room_program ${XD_JOINED_SHADER})
add_test(NAME pictures_room_unsmoothed COMMAND test_room_program ${XD_JOINED_SHADER} unsmoothed)

# Exact and fast math
add_executable(test_fused tests/math/test_fused.cpp)
add_executable(test_sqrt tests/math/test_sqrt.c)
foreach(name test_fused test_sqrt)
  target_link_libraries(${name} PRIVATE xd_port m)
  target_compile_options(${name} PRIVATE -ffp-contract=off)
endforeach()
add_executable(test_matrix tests/math/test_matrix.c)
target_link_libraries(test_matrix PRIVATE xd_port m)
add_test(NAME math_matrix COMMAND test_matrix)
add_test(NAME math_fused COMMAND test_fused)
add_test(NAME math_square_root COMMAND test_sqrt)
add_test(NAME math_header COMMAND sh ${PROJECT_SOURCE_DIR}/tests/math/check_header.sh
  ${PROJECT_BINARY_DIR}/math-header)

# Sound. The 3DS output runs against a stand-in for the sound chip.
set(XD_SOUND_DUMP ${PROJECT_BINARY_DIR}/sound-dump)
file(MAKE_DIRECTORY ${XD_SOUND_DUMP})
add_executable(test_audio tests/audio/test_audio.c)
target_link_libraries(test_audio PRIVATE xd_port m)
add_executable(test_sound_out tests/audio/test_out.c tests/audio/fake3ds/fake_ndsp.c
  platform/n3ds/audio/xd_out_ndsp.c)
target_include_directories(test_sound_out PRIVATE tests/audio tests/audio/fake3ds)
target_link_libraries(test_sound_out PRIVATE xd_port Threads::Threads m)
add_test(NAME sound COMMAND test_audio ${XD_SOUND_DUMP})
add_test(NAME sound_output COMMAND test_sound_out)
# This test makes its sample sounds once and leaves them for the system to free.
set_tests_properties(sound_output PROPERTIES ENVIRONMENT ASAN_OPTIONS=detect_leaks=0)
set_tests_properties(sound PROPERTIES FIXTURES_SETUP sound_dump)
find_program(XD_FFMPEG ffmpeg)
if(XD_FFMPEG)
  add_test(NAME sound_second_decoder COMMAND Python3::Interpreter -I
    ${PROJECT_SOURCE_DIR}/tests/audio/outside_decoder.py ${XD_SOUND_DUMP} ${XD_FFMPEG})
  set_tests_properties(sound_second_decoder PROPERTIES FIXTURES_REQUIRED sound_dump)
endif()

# Movies, all made by the tests themselves
add_executable(test_movies tests/movies/test_movies.c tests/movies/make_movie.c)
target_link_libraries(test_movies PRIVATE xd_movies m Threads::Threads)
foreach(part pictures sound file damage screen player)
  add_test(NAME movies_${part} COMMAND test_movies ${part})
endforeach()
# The code for the 3DS's colour converter, on a stand-in for the converter
add_executable(test_movies_converter
  tests/movies/test_y2r.c
  tests/movies/fake3ds/fake_y2r.c
  platform/n3ds/movie/xd_movie_y2r.c)
target_include_directories(test_movies_converter PRIVATE tests/movies/fake3ds)
target_link_libraries(test_movies_converter PRIVATE xd_movies)
add_test(NAME movies_converter COMMAND test_movies_converter)
# From the decoder to the 3DS's screen: the drawing, on the simulated 3DS
add_executable(test_movies_drawing
  tests/movies/test_drawing.cpp
  tests/movies/make_movie.c
  platform/n3ds/gx/tex_citro3d.cpp
  platform/n3ds/movie/xd_movie_gpu.cpp)
target_link_libraries(test_movies_drawing PRIVATE geometry_rig material_state xd_movies m)
add_test(NAME movies_drawing COMMAND test_movies_drawing ${XD_SHADER})
# The report on the player's own movies, tried on ours
add_executable(xd_movie_check tools/xd_movie_check/xd_movie_check.c)
target_link_libraries(xd_movie_check PRIVATE xd_movies)
set(XD_MOVIE_DUMP ${PROJECT_BINARY_DIR}/movie-dump)
file(MAKE_DIRECTORY ${XD_MOVIE_DUMP})
add_test(NAME movies_dump COMMAND test_movies dump ${XD_MOVIE_DUMP})
set_tests_properties(movies_dump PROPERTIES FIXTURES_SETUP movie_dump)
add_test(NAME movies_check_tool COMMAND xd_movie_check
  ${XD_MOVIE_DUMP}/coarse.thp ${XD_MOVIE_DUMP}/fine.thp ${XD_MOVIE_DUMP}/pauses.thp ${XD_MOVIE_DUMP}/plain.thp)
set_tests_properties(movies_check_tool PROPERTIES FIXTURES_REQUIRED movie_dump)
if(XD_FFMPEG)
  add_test(NAME movies_other_decoders COMMAND Python3::Interpreter -I
    ${PROJECT_SOURCE_DIR}/tests/movies/outside_decoders.py ${XD_MOVIE_DUMP} ${XD_FFMPEG})
  set_tests_properties(movies_other_decoders PROPERTIES FIXTURES_REQUIRED movie_dump)
endif()

# System layer. Its tests run on a made-up machine with a made-up disc, each in
# a process of its own; then once more with real threads, clock and files.
set(XD_SYSTEM_RUN ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/system/run_tests.py)
add_executable(test_system
  tests/system/fake_disc.c
  tests/system/host_virtual.c
  tests/system/stand_ins.c
  tests/system/test_card.c
  tests/system/test_card_save.c
  tests/system/test_disc.c
  tests/system/test_gsthread.c
  tests/system/test_io.c
  tests/system/test_main.c
  tests/system/test_rel.c
  tests/system/test_sched.c
  tests/system/test_time.c)
target_link_libraries(test_system PRIVATE xd_system)
add_executable(test_system_threads
  tests/system/host_pthread.c
  tests/system/stand_ins.c
  tests/system/threads_main.c)
target_link_libraries(test_system_threads PRIVATE xd_system Threads::Threads)
add_test(NAME system COMMAND ${XD_SYSTEM_RUN} --program $<TARGET_FILE:test_system>)
add_test(NAME system_real_threads COMMAND ${XD_SYSTEM_RUN} --program $<TARGET_FILE:test_system_threads>)
add_test(NAME system_other_processors COMMAND ${XD_SYSTEM_RUN} --others ${PROJECT_BINARY_DIR}/system-others)
# These count real time, so nothing else runs beside them.
set_tests_properties(system_real_threads PROPERTIES RUN_SERIAL TRUE)

# Data tables. The made-up module and the variables stand below 4 GB, where the
# 32-bit addresses inside a table can reach them.
set(XD_TABLES_RUN ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/tables/table_tests.py)
add_executable(test_tables
  tests/system/fake_disc.c
  tests/system/host_virtual.c
  tests/system/test_main.c
  tests/tables/fill.c
  tests/tables/module_maker.c
  tests/tables/test_tables.c
  tests/tables/variables.c)
target_include_directories(test_tables PRIVATE tests/system)
target_link_libraries(test_tables PRIVATE xd_tables xd_system)
target_link_options(test_tables PRIVATE -no-pie)
add_test(NAME tables COMMAND ${XD_TABLES_RUN} --program $<TARGET_FILE:test_tables>)
add_test(NAME tables_other_processors COMMAND ${XD_TABLES_RUN} --others ${PROJECT_BINARY_DIR}/tables-others)

# Saves: the PC program that converts one, and its tests, which build it again
# with checkers and with other compilers.
add_executable(xd_saveconv tools/xd_saveconv.c)
target_include_directories(xd_saveconv PRIVATE platform/n3ds/card)
target_link_libraries(xd_saveconv PRIVATE xd_system)
add_test(NAME saves COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/saves/run_tests.py)
set_tests_properties(saves PROPERTIES PROCESSORS 4)

# Tests with the game's own source, from XD_DECOMP.
if(XD_DECOMP)
  find_program(XD_CLANG clang)
  find_program(XD_LLD ld.lld)
  set(XD_GAME_DIR ${PROJECT_BINARY_DIR}/game-source)
  set(XD_GAME_TEST ${PROJECT_SOURCE_DIR}/tests/geo/game_source)
  add_custom_command(OUTPUT ${XD_GAME_DIR}/libgame.a
    COMMAND ${CMAKE_COMMAND} -E env "XD_DECOMP=${XD_DECOMP}" sh ${XD_GAME_TEST}/build.sh ${XD_GAME_DIR}
    DEPENDS ${XD_GAME_TEST}/build.sh ${XD_GAME_TEST}/prepare.py ${XD_GAME_TEST}/game_side.c
            ${XD_GAME_TEST}/game_api.h ${XD_GAME_TEST}/host.h
    COMMENT "Building the game's drawing source from ${XD_DECOMP}" VERBATIM)
  add_custom_target(game_source DEPENDS ${XD_GAME_DIR}/libgame.a)
  add_executable(test_geometry_game_source ${XD_GAME_TEST}/game_source_test.cpp)
  add_dependencies(test_geometry_game_source game_source)
  target_link_libraries(test_geometry_game_source PRIVATE geometry_rig ${XD_GAME_DIR}/libgame.a)
  add_test(NAME geometry_game_source COMMAND test_geometry_game_source ${XD_SHADER})

  # The materials part reads back what the game's graphics library writes.
  set(XD_REGS_DIR ${PROJECT_BINARY_DIR}/game-registers)
  set(XD_REGS_TEST ${PROJECT_SOURCE_DIR}/tests/materials/gx_regs)
  add_custom_command(OUTPUT ${XD_REGS_DIR}/libgxregs.a
    COMMAND ${CMAKE_COMMAND} -E env "XD_DECOMP=${XD_DECOMP}" sh ${XD_REGS_TEST}/build.sh ${XD_REGS_DIR}
    DEPENDS ${XD_REGS_TEST}/build.sh ${XD_REGS_TEST}/game_side.c ${XD_REGS_TEST}/host.h
    COMMENT "Building the game's graphics register source from ${XD_DECOMP}" VERBATIM)
  add_custom_target(game_registers DEPENDS ${XD_REGS_DIR}/libgxregs.a)
  add_executable(test_material_registers ${XD_REGS_TEST}/gx_regs_test.cpp)
  add_dependencies(test_material_registers game_registers)
  target_link_libraries(test_material_registers PRIVATE xd_port ${XD_REGS_DIR}/libgxregs.a)
  add_test(NAME material_registers_game_source COMMAND test_material_registers)

  # Every material the game's own compiler can make of up to one texture, planned
  # and drawn. The program does larger sets too; docs/materials.md has the figures.
  set(XD_CENSUS_DIR ${PROJECT_BINARY_DIR}/game-materials)
  set(XD_CENSUS_TEST ${PROJECT_SOURCE_DIR}/tests/materials/texp_census)
  add_custom_command(OUTPUT ${XD_CENSUS_DIR}/libgamemat.a
    COMMAND ${CMAKE_COMMAND} -E env "XD_DECOMP=${XD_DECOMP}" sh ${XD_CENSUS_TEST}/build_game_objs.sh ${XD_CENSUS_DIR}
    DEPENDS ${XD_CENSUS_TEST}/build_game_objs.sh ${XD_CENSUS_TEST}/drive.c ${XD_CENSUS_TEST}/drive.h
            ${XD_CENSUS_TEST}/prelude.h ${XD_CENSUS_TEST}/stubs.py ${PROJECT_SOURCE_DIR}/platform/n3ds/gx/mat_gx.h
    COMMENT "Building the game's material source from ${XD_DECOMP}" VERBATIM)
  add_custom_target(game_materials DEPENDS ${XD_CENSUS_DIR}/libgamemat.a)
  add_executable(material_census ${XD_CENSUS_TEST}/census.cpp)
  add_dependencies(material_census game_materials)
  target_include_directories(material_census PRIVATE tests/materials)
  target_link_libraries(material_census PRIVATE xd_port ${XD_CENSUS_DIR}/libgamemat.a Threads::Threads)
  add_test(NAME material_census_game_source COMMAND material_census plain 4 40)

  # The system layer under the game's own thread, file, controller and save code.
  # The game's files are compiled once, for all these tests.
  set(XD_GAME_RUN Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/system/game_source/run_game_tests.py
    --work ${PROJECT_BINARY_DIR}/game-files)
  add_test(NAME game_files_compile COMMAND ${XD_GAME_RUN} --decomp ${XD_DECOMP})
  add_test(NAME system_game_source COMMAND ${XD_GAME_RUN})
  # Every structure of the game's files, held against the GameCube's
  add_test(NAME structures_game_source COMMAND Python3::Interpreter
    ${PROJECT_SOURCE_DIR}/tests/system/game_source/check_structures.py
    --decomp ${XD_DECOMP} --work ${PROJECT_BINARY_DIR}/game-files)
  add_test(NAME tables_game_source COMMAND ${XD_TABLES_RUN}
    --decomp ${XD_DECOMP} --work ${PROJECT_BINARY_DIR}/game-files)
  # The game's own drawing code and picture loop, on the simulated 3DS
  add_test(NAME pictures_game_source COMMAND Python3::Interpreter
    ${PROJECT_SOURCE_DIR}/tests/screen/game_source/run_game_pictures.py --work ${PROJECT_BINARY_DIR}/game-files
    --decomp ${XD_DECOMP} --shader ${XD_JOINED_SHADER} --sound ${XD_SOUND_LIBRARY_FLAGS} -- ${XD_SOUND_LIBRARY})
  # The game's own main, from its first line into its picture loop
  add_test(NAME start_game_source COMMAND Python3::Interpreter
    ${PROJECT_SOURCE_DIR}/tests/screen/game_source/run_game_pictures.py --work ${PROJECT_BINARY_DIR}/game-files
    --decomp ${XD_DECOMP} --shader ${XD_JOINED_SHADER} --start)
  set_tests_properties(pictures_game_source PROPERTIES SKIP_RETURN_CODE 77 FIXTURES_SETUP game_start)
  set_tests_properties(start_game_source PROPERTIES SKIP_RETURN_CODE 77 FIXTURES_REQUIRED game_start)
  # The same with pictures that take longer, and with presses no longer than so many ms
  foreach(more 22 36)
    foreach(press 50 20)
      add_test(NAME start_press_${press}_slower_${more} COMMAND Python3::Interpreter
        ${PROJECT_SOURCE_DIR}/tests/screen/game_source/run_game_pictures.py --work ${PROJECT_BINARY_DIR}/game-files
        --decomp ${XD_DECOMP} --shader ${XD_JOINED_SHADER} --start --slow ${more} --press ${press})
      set_tests_properties(start_press_${press}_slower_${more} PROPERTIES SKIP_RETURN_CODE 77 FIXTURES_REQUIRED game_start)
    endforeach()
    add_test(NAME start_at_slower_${more} COMMAND Python3::Interpreter
      ${PROJECT_SOURCE_DIR}/tests/screen/game_source/run_game_pictures.py --work ${PROJECT_BINARY_DIR}/game-files
      --decomp ${XD_DECOMP} --shader ${XD_JOINED_SHADER} --start --slow ${more})
    set_tests_properties(start_at_slower_${more} PROPERTIES SKIP_RETURN_CODE 77 FIXTURES_REQUIRED game_start)
  endforeach()
  if(XD_ARM_LINUX_GXX AND XD_QEMU_ARM)
    add_test(NAME arm11_pictures_game_source COMMAND Python3::Interpreter
      ${PROJECT_SOURCE_DIR}/tests/screen/game_source/run_game_pictures.py --work ${PROJECT_BINARY_DIR}/game-files
      --decomp ${XD_DECOMP} --shader ${XD_JOINED_SHADER} --arm --sound ${XD_SOUND_LIBRARY_FLAGS} -- ${XD_SOUND_LIBRARY})
    add_test(NAME arm11_start_game_source COMMAND Python3::Interpreter
      ${PROJECT_SOURCE_DIR}/tests/screen/game_source/run_game_pictures.py --work ${PROJECT_BINARY_DIR}/game-files
      --decomp ${XD_DECOMP} --shader ${XD_JOINED_SHADER} --arm --start)
    set_tests_properties(arm11_pictures_game_source PROPERTIES PROCESSORS 4 FIXTURES_REQUIRED game_files
      FIXTURES_SETUP game_start_arm)
    set_tests_properties(arm11_start_game_source PROPERTIES FIXTURES_REQUIRED game_start_arm)
  endif()
  # The game's own movie player on the decoder
  add_test(NAME movies_game_source COMMAND Python3::Interpreter
    ${PROJECT_SOURCE_DIR}/tests/movies/game_source/run_movie_tests.py --work ${PROJECT_BINARY_DIR}/game-files)
  set_tests_properties(game_files_compile PROPERTIES PROCESSORS 4 FIXTURES_SETUP game_files)
  set_tests_properties(system_game_source structures_game_source tables_game_source movies_game_source pictures_game_source
    PROPERTIES FIXTURES_REQUIRED game_files)
  set_tests_properties(tables_game_source movies_game_source pictures_game_source PROPERTIES PROCESSORS 4)

  # The game's own save code, as on a 3DS and as on a GameCube, reads converted saves.
  if(XD_CLANG AND XD_LLD)
    add_test(NAME saves_game_source COMMAND Python3::Interpreter
      ${PROJECT_SOURCE_DIR}/tests/saves/game_source/run.py
      --decomp ${XD_DECOMP} --work ${PROJECT_BINARY_DIR}/saves-game --full)
    set_tests_properties(saves_game_source PROPERTIES PROCESSORS 4)
  endif()

  # The game's own sound library, playing through the mixer on the system layer
  add_test(NAME sound_library_game_source COMMAND Python3::Interpreter
    ${PROJECT_SOURCE_DIR}/tests/audio/library/run_library_test.py
    ${PROJECT_BINARY_DIR}/sound-library ${XD_SOUND_LIBRARY_FLAGS} -- ${XD_SOUND_LIBRARY})

  add_test(NAME math_header_game_source COMMAND sh ${PROJECT_SOURCE_DIR}/tests/math/check_header.sh
    ${PROJECT_BINARY_DIR}/math-header-game ${XD_DECOMP})
  add_test(NAME math_game_source COMMAND sh ${PROJECT_SOURCE_DIR}/tests/math/compare_with_game.sh
    ${XD_DECOMP} ${PROJECT_BINARY_DIR}/math-game)
  add_test(NAME math_matrix_game_source COMMAND Python3::Interpreter
    ${PROJECT_SOURCE_DIR}/tests/math/compare_matrix.py ${XD_DECOMP} ${PROJECT_BINARY_DIR}/math-matrix-game)
  add_test(NAME math_policy COMMAND Python3::Interpreter
    ${PROJECT_SOURCE_DIR}/tools/fused_policy.py check ${XD_DECOMP})
endif()
