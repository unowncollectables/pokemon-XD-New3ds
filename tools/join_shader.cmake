# Puts the lighting (mat_light.pica) into the vertex shader (geo.v.pica):
#
#   cmake -DSHADER=geo.v.pica -DLIGHT=mat_light.pica -DOUT=joined.v.pica -P tools/join_shader.cmake
#
# Each part is written and tested by itself. The lighting's text stands in place of
# the marked line, and the declarations it lists in its comments go in front of the
# outputs, so that their places are the ones both parts were written for.
# In CMake's own words, so that a build of the 3DS test programs needs nothing more.
cmake_minimum_required(VERSION 3.20)
file(READ "${SHADER}" shader)
file(READ "${LIGHT}" light)
# CMake takes a semicolon for the end of a list's entry; a pica file starts comments with it.
string(ASCII 1 comment)
foreach(text shader light)
  string(REPLACE "\r" "" ${text} "${${text}}")
  string(REPLACE ";" "${comment}" ${text} "\n${${text}}")
  string(REPLACE "[" "<(" ${text} "${${text}}")   # and a bracket keeps entries together
  string(REPLACE "]" ")>" ${text} "${${text}}")
endforeach()

string(REGEX MATCHALL "\n${comment}[ \t]+\\.(fvec|ivec|bool)[ \t][^${comment}\n]*" found "${light}")
set(declared "")
foreach(line IN LISTS found)
  string(REGEX REPLACE "^\n${comment}[ \t]+" "" line "${line}")
  string(REGEX REPLACE "[ \t]+$" "" line "${line}")
  string(APPEND declared "${line}\n")
endforeach()
string(REGEX REPLACE "\n${comment}[^\n]*" "" body "${light}")
string(STRIP "${body}" body)

set(mark "\n[ \t]*${comment} ---- LIGHTING ----[ \t]*\n")
string(REGEX MATCHALL "${mark}" marks "${shader}")
list(LENGTH marks count)
string(FIND "${shader}" "\n.out " outputs)
if(NOT count EQUAL 1 OR outputs LESS 0 OR declared STREQUAL "" OR body STREQUAL "")
  message(FATAL_ERROR "join_shader: the shader or the lighting isn't what this expects")
endif()
string(SUBSTRING "${shader}" 0 ${outputs} before)
string(SUBSTRING "${shader}" ${outputs} -1 after)
set(shader "${before}\n${declared}${after}")
string(REGEX MATCH "${mark}" line "${shader}")
string(REPLACE "${line}" "\n\t${body}\n" shader "${shader}")
string(REPLACE "<(" "[" shader "${shader}")
string(REPLACE ")>" "]" shader "${shader}")
string(REPLACE "${comment}" ";" shader "${shader}")
string(REGEX REPLACE "^\n" "" shader "${shader}")
file(WRITE "${OUT}" "${shader}")
