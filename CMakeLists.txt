# The one build file for the whole tree. Every part of the port is added here,
# so that everything on main is compiled and tested together.
cmake_minimum_required(VERSION 3.20)
project(xd_new3ds LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Repository rules: nothing from the game, no archives, no build output.
add_test(NAME repo_contents
  COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tools/check_repo.py --history)
add_test(NAME repo_check_itself
  COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/repo/test_check_repo.py)
