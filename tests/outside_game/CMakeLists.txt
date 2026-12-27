# A game in a repository of its own, as far as CMake's scopes go: kuki is a directory beside the
# game's and not above it, so a variable `cmake/KukiGame.cmake` sets for kuki's own directory is not
# there when the game calls one of its functions. Every game in `games/` is below kuki and sees them
# all, which is how a function that worked in each of them failed to configure outside.
#
# Configured by the `OutsideGame.Configures` test, and built by nothing: no language is enabled and
# no engine is added, so it takes a second. It declares its tests as a game does and checks they were
# recorded.
cmake_minimum_required(VERSION 3.31)
project(OutsideGame LANGUAGES NONE)
set(KUKI_BUILD_TESTS ON)
enable_testing()
add_subdirectory(kuki)
kuki_add_blender_check(
  OutsideGame.Check
  "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
  "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
)
kuki_add_blend_script_check(
  OutsideGame.Script
  "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
  "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
)
file(READ "${Kuki_BINARY_DIR}/blender_test_inputs.txt" inputs)
foreach(name OutsideGame.Check OutsideGame.Script)
  if(NOT inputs MATCHES "${name}\t")
    message(
      FATAL_ERROR
      "${name} is not in blender_test_inputs.txt, which has:\n${inputs}"
    )
  endif()
endforeach()
