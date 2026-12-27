project(KukiTest)
enable_testing()
include(CTest)
include(GoogleTest)
file(
  GLOB_RECURSE C_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
)
file(
  GLOB_RECURSE CPP_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
add_executable(${PROJECT_NAME} ${C_SOURCES} ${CPP_SOURCES})
if(KUKI_ENABLE_LINTING AND CLANG_TIDY_EXE)
  enable_clang_tidy(${PROJECT_NAME})
endif()
target_include_directories(
  ${PROJECT_NAME}
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
# glfw for `input_trigger_test.cpp`, which writes triggers in GLFW's numbers as saved preferences do.
target_link_libraries(${PROJECT_NAME} PRIVATE KukiEngineInternal glfw gtest)
# Direct3D's headers and libraries for `gpu_entities_test.cpp`, which runs a kernel on Windows' software
# adapter.
if(TARGET kuki_d3d12)
  target_link_libraries(${PROJECT_NAME} PRIVATE kuki_d3d12)
endif()
# A real face for the font's tests, read where it lies rather than staged beside the executable.
target_compile_definitions(
  ${PROJECT_NAME}
  PRIVATE KUKI_TEST_FONT="${Kuki_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf"
)
# The engine's tests and the CLI's, and no game's: a game's tests are beside its code, in
# `games/<name>/tests/`, made by `kuki_add_game_tests` the same way here as in a repository of its own.
#
# How `kuki new` makes a game's names from the one it is given, compiled in as it is. The rest of
# the CLI runs git and CMake, which a test of its own would have to stand up a repository for.
target_sources(
  ${PROJECT_NAME}
  PRIVATE "${Kuki_SOURCE_DIR}/cli/src/game_name.cpp"
)
target_include_directories(
  ${PROJECT_NAME}
  PRIVATE "${Kuki_SOURCE_DIR}/cli/include"
)
# Every installed header in one translation unit, compiled with what a game is given and nothing
# more: `KukiEngine` alone, so `engine/internal/` is not on the include path and glfw's headers are
# not either. It fails to build if a public header includes an internal one, or names something
# from a library a game does not link -- either of which would build here, where everything is on
# the path, and break the first game built against a release. Built with the tests, which is where
# CI builds it.
file(
  GLOB KUKI_PUBLIC_HEADERS
  CONFIGURE_DEPENDS
  "${Kuki_SOURCE_DIR}/engine/include/*.hpp"
)
set(KUKI_PUBLIC_HEADERS_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/public_headers.cpp")
set(KUKI_PUBLIC_HEADERS_TEXT "")
foreach(header ${KUKI_PUBLIC_HEADERS})
  get_filename_component(name "${header}" NAME)
  string(
    APPEND KUKI_PUBLIC_HEADERS_TEXT
    "#include <${name}>
"
  )
endforeach()
file(
  CONFIGURE
  OUTPUT "${KUKI_PUBLIC_HEADERS_SOURCE}"
  CONTENT "${KUKI_PUBLIC_HEADERS_TEXT}"
)
add_library(KukiPublicHeaders OBJECT "${KUKI_PUBLIC_HEADERS_SOURCE}")
target_link_libraries(KukiPublicHeaders PRIVATE KukiEngine)
add_dependencies(${PROJECT_NAME} KukiPublicHeaders)
# Mistakes the engine promises to refuse at compile time: an archetype a world never declared, a
# query no archetype answers, a component an entity was not made with, two flags of one name. A
# promise like that is only kept if something breaks when it stops being, and the thing that breaks
# has to be a build. So each of these sources is a target of its own, left out of the build, and a
# test builds it and passes only if the compiler's output carries the message the source's first
# line expects -- the engine's own `static_assert`. A source that compiled fails its test, and so
# does one that failed for some other reason, which is what a missing include would look like.
#
# Serial, because each one runs the build tool in this tree, and two at once would fight over it.
file(
  GLOB COMPILE_FAIL_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/compile_fail/*.cpp"
)
foreach(source ${COMPILE_FAIL_SOURCES})
  get_filename_component(name "${source}" NAME_WE)
  set(target KukiCompileFail_${name})
  add_library(${target} OBJECT EXCLUDE_FROM_ALL "${source}")
  target_link_libraries(${target} PRIVATE KukiEngine)
  file(STRINGS "${source}" expected LIMIT_COUNT 1 REGEX "^// expect: ")
  string(REPLACE "// expect: " "" expected "${expected}")
  add_test(
    NAME CompileFail.${name}
    COMMAND
      ${CMAKE_COMMAND} --build "${Kuki_BINARY_DIR}" --target ${target} --config
      $<CONFIG>
  )
  set_tests_properties(
    CompileFail.${name}
    PROPERTIES PASS_REGULAR_EXPRESSION "${expected}" RUN_SERIAL TRUE
  )
endforeach()
# The names the CLAUDE.md files and skills give, each looked for in the sources; see the script. A
# test rather than a CI step so a local ctest runs it too, and skipped, with a note, where there is
# no Python to run it with.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(
    NAME Docs.NamesExist
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/check_docs.py"
  )
else()
  message(STATUS "No Python, so Docs.NamesExist is not registered")
endif()
# A game in a repository of its own, configured as far as declaring its tests; see the project. Told
# that CMake is its Blender, which is only looked at and never run, so it needs none.
add_test(
  NAME OutsideGame.Configures
  COMMAND
    ${CMAKE_COMMAND} --fresh -S "${CMAKE_CURRENT_SOURCE_DIR}/outside_game" -B
    "${CMAKE_CURRENT_BINARY_DIR}/outside_game" -G "${CMAKE_GENERATOR}"
    "-DKUKI_BLENDER_EXECUTABLE=${CMAKE_COMMAND}"
)
# Discovered when the tests are run and not when the binary links, so a build runs no test program
# to list its cases.
#
# Each case is a test of its own, in a program of its own, but for those of a generated town. A town
# takes seconds to make in a debug build, and as separate programs the cases made the same few over
# and over, which was most of the time the tests took. They are one test, and share the towns they look
# at (`towns.hpp`). A suite that is not listed here only runs slower.
set(
  TOWN_SUITES
  LandPlan
  Landmarks
  PlannedPlots
  PlannedStreets
  Services
  StreetGenerator
  StreetPlots
  StreetSurface
  StripFields
)
list(TRANSFORM TOWN_SUITES APPEND ".*")
list(JOIN TOWN_SUITES ":" TOWN_FILTER)
gtest_discover_tests(
  ${PROJECT_NAME}
  TEST_FILTER "-${TOWN_FILTER}"
  DISCOVERY_MODE PRE_TEST
)
add_test(
  NAME Towns
  COMMAND
    ${PROJECT_NAME} "--gtest_filter=${TOWN_FILTER}"
    --gtest_fail_if_no_test_selected
)
install(
  TARGETS ${PROJECT_NAME}
  DESTINATION "${CMAKE_INSTALL_BINDIR}"
  COMPONENT ${PROJECT_NAME}
)
