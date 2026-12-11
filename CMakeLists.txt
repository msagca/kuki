cmake_minimum_required(VERSION 3.31)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Export compile commands")
set(CMAKE_CXX_STANDARD 23 CACHE STRING "C++ standard version to use")
set(
  CMAKE_CXX_STANDARD_REQUIRED
  ON
  CACHE BOOL
  "Require the specified C++ standard"
)
set(
  CMAKE_CXX_EXTENSIONS
  OFF
  CACHE BOOL
  "Allow compiler-specific C++ extensions"
)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared libraries")
if(BUILD_SHARED_LIBS)
  set(
    CMAKE_POSITION_INDEPENDENT_CODE
    ON
    CACHE BOOL
    "Enable position independent code"
  )
endif()
# Vendored libraries that have no shared-build support of their own are built static whatever
# BUILD_SHARED_LIBS says, so they end up inside whatever links them instead of becoming a DLL that
# exports nothing. Windows hides every symbol by default, and these have no export annotations:
# the kaitai runtimes, whereami and tinyexr have none at all. Adding them would mean patching a
# submodule, which is not ours to patch -- so they are linked in rather than shipped beside us.
#
# The ones left alone below -- assimp, glfw, glm, spdlog -- carry their own export macros and
# become real DLLs under BUILD_SHARED_LIBS, which is what makes them separately updatable.
macro(kuki_static_subdirectory path)
  set(KUKI_SHARED_BEFORE ${BUILD_SHARED_LIBS})
  set(BUILD_SHARED_LIBS OFF)
  add_subdirectory("${path}")
  set(BUILD_SHARED_LIBS ${KUKI_SHARED_BEFORE})
endmacro()
find_program(CLANG_TIDY_EXE NAMES clang-tidy)
function(enable_clang_tidy target)
  set(
    CLANG_TIDY_CHECKS
    "bugprone-*,performance-*,portability-*,clang-analyzer-*,-bugprone-narrowing-conversions,-bugprone-easily-swappable-parameters"
  )
  set(
    CLANG_TIDY_OPTS
    ${CLANG_TIDY_EXE}
    -checks=${CLANG_TIDY_CHECKS}
    -header-filter=^${CMAKE_CURRENT_SOURCE_DIR}/include/.*
  )
  set_target_properties(
    ${target}
    PROPERTIES CXX_CLANG_TIDY "${CLANG_TIDY_OPTS}"
  )
endfunction()
# Nought throughout until there is something to call a release. The number is printed by `kuki`
# and stamped on the installer, and anything higher would be a claim.
project(Kuki VERSION 0.0.0)
string(TOUPPER ${PROJECT_NAME} PROJECT_NAME_UPPER)
# Whether a directory can actually be written to, asked by writing to it.
#
# A real creation rather than an inspection of permissions, because that is the question that
# matters and it is the one Windows answers least predictably from the outside: an inherited deny,
# a read-only attribute and a missing elevation all end differently in the ACL and identically at
# the point of writing.
#
# The prefix itself usually does not exist yet, so what is probed is the nearest ancestor that
# does -- which is the directory the install would have to create the prefix inside.
function(kuki_directory_is_writable directory result)
  set(existing "${directory}")
  while(NOT EXISTS "${existing}")
    get_filename_component(parent "${existing}" DIRECTORY)
    if(parent STREQUAL "" OR parent STREQUAL existing)
      break()
    endif()
    set(existing "${parent}")
  endwhile()
  set(probe "${existing}/.kuki-install-probe")
  execute_process(
    COMMAND ${CMAKE_COMMAND} -E make_directory "${probe}"
    RESULT_VARIABLE status
    OUTPUT_QUIET
    ERROR_QUIET
  )
  if(status EQUAL 0)
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E rm -rf "${probe}"
      OUTPUT_QUIET
      ERROR_QUIET
    )
    set(${result} TRUE PARENT_SCOPE)
  else()
    set(${result} FALSE PARENT_SCOPE)
  endif()
endfunction()
# Where `cmake --install` puts things when nobody has said otherwise, which on Windows is under
# Program Files and needs an elevated shell to write to. A build configured from an ordinary
# terminal would otherwise get all the way to the install before failing on the first copy, so the
# prefix moves into the user's own tree instead -- the arrangement `pip install --user` and
# `cargo install` both settle on, and the reason `~/.local` exists.
#
# Only when the prefix is CMake's own default. Anything given with -DCMAKE_INSTALL_PREFIX, set by a
# preset, or already in the cache from an earlier configure is a decision somebody made, and is left
# alone even if it turns out to be unwritable: being quietly redirected somewhere other than where
# you said is worse than being told you cannot write where you said.
#
# Decided here, at configure time, because that is when the prefix is baked into the install script.
# A build configured unelevated and installed from an elevated shell afterwards still installs to
# the fallback -- reconfigure with -DCMAKE_INSTALL_PREFIX to say otherwise.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  kuki_directory_is_writable("${CMAKE_INSTALL_PREFIX}" KUKI_PREFIX_WRITABLE)
  if(NOT KUKI_PREFIX_WRITABLE)
    if(WIN32)
      file(TO_CMAKE_PATH "$ENV{USERPROFILE}" KUKI_HOME)
    else()
      file(TO_CMAKE_PATH "$ENV{HOME}" KUKI_HOME)
    endif()
    if(KUKI_HOME AND IS_DIRECTORY "${KUKI_HOME}")
      set(KUKI_FALLBACK_PREFIX "${KUKI_HOME}/.local")
      message(
        STATUS
        "Install prefix: ${CMAKE_INSTALL_PREFIX} is not writable, so ${KUKI_FALLBACK_PREFIX} is used instead. Run the configure from an elevated shell, or pass -DCMAKE_INSTALL_PREFIX, to install elsewhere."
      )
      set(
        CMAKE_INSTALL_PREFIX
        "${KUKI_FALLBACK_PREFIX}"
        CACHE PATH
        "Install path prefix, prepended onto install directories"
        FORCE
      )
    else()
      # Nothing to fall back to, so the default stands and the install fails where it always would.
      # Said now rather than then, because a warning at configure time is one somebody reads.
      message(
        WARNING
        "Install prefix: ${CMAKE_INSTALL_PREFIX} is not writable and no home directory could be found to fall back on. `cmake --install` will fail unless it is run elevated or given -DCMAKE_INSTALL_PREFIX."
      )
    endif()
  endif()
endif()
include(GNUInstallDirs)
# The functions a game's CMakeLists.txt calls -- `kuki_add_game` and the rest -- in a file of their
# own, so that a game in a repository of its own, which adds kuki as a subdirectory, gets them too.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/KukiGame.cmake")
option(
  ${PROJECT_NAME_UPPER}_BUILD_TESTS
  "Build the tests: the engine's, the CLI's and each game's"
  OFF
)
option(${PROJECT_NAME_UPPER}_BUILD_GAMES "Build sample games" OFF)
option(${PROJECT_NAME_UPPER}_ENABLE_LINTING "Enable linting" OFF)
# Claims the cache entry for the generator list before any vendored project can.
#
# Empty means the generators are picked per platform, which is exactly what this project wants, so
# empty is the value it wants to keep: on Windows the installer section below reads it as Inno
# Setup, elsewhere CPack picks from the platform -- a tarball on Linux, a drag-and-drop bundle on
# macOS.
#
# It has to be claimed rather than simply left alone, because `external/spdlog/cmake/spdlogCPack.cmake`
# pins it to "TGZ;ZIP" for spdlog's own releases and does it in the cache, which every project in
# the build shares. That file is reached because SPDLOG_INSTALL is on, which is wanted for the
# install rules that come with it, so the setting arrives as a side effect of something worth
# having. The effect was that a vendored logging library decided what this project ships: two
# archives, on a machine with an installer's tools installed and an installer configured for it.
#
# Writing the entry first is what settles it. `set(... CACHE ...)` without FORCE only writes when
# the entry does not already exist, so spdlog's copy becomes a no-op -- and by the same rule this
# one is a no-op when someone has passed -DCPACK_GENERATOR themselves, which is the one answer that
# should outrank both.
set(
  CPACK_GENERATOR
  ""
  CACHE STRING
  "Generators CPack builds packages with. Empty means Inno Setup on Windows, the platform's own default elsewhere."
)
# third party libraries
## glm
# First of the vendored projects deliberately. Once install rules are on, assimp, glfw and glm each
# want to add an `uninstall` target; assimp and glfw skip it when one already exists and glm does
# not, so glm has to be the one that gets there first. The alternative is patching a submodule.
set(GLM_BUILD_INSTALL ON CACHE BOOL "")
# Static whatever the rest is. glm is all but header-only: as a DLL it exports nothing, and a DLL
# that exports nothing gets no import library from the Microsoft linker, so the engine then fails
# to link against a glm.lib that was never written.
kuki_static_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/glm")
## assimp
set(ASSIMP_BUILD_ALL_EXPORTERS_BY_DEFAULT OFF CACHE BOOL "")
set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "")
set(ASSIMP_BUILD_ASSIMP_VIEW OFF CACHE BOOL "")
set(ASSIMP_BUILD_FBX_IMPORTER ON CACHE BOOL "")
set(ASSIMP_BUILD_GLTF_IMPORTER ON CACHE BOOL "")
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "")
set(ASSIMP_INJECT_DEBUG_POSTFIX OFF CACHE BOOL "")
set(ASSIMP_INSTALL ON CACHE BOOL "")
set(ASSIMP_INSTALL_PDB OFF CACHE BOOL "")
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/assimp")
## directx 12 (windows only)
if(WIN32)
  set(DXHEADERS_BUILD_TEST OFF CACHE BOOL "")
  set(DXHEADERS_BUILD_GOOGLE_TEST OFF CACHE BOOL "")
  set(DXHEADERS_INSTALL OFF CACHE BOOL "")
  kuki_static_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/DirectX-Headers")
  add_library(kuki_d3d12 INTERFACE)
  target_link_libraries(
    kuki_d3d12
    INTERFACE DirectX-Headers DirectX-Guids d3d12 dxgi dxguid d3dcompiler
  )
  target_compile_definitions(kuki_d3d12 INTERFACE KUKI_HAS_DIRECTX=1)
  get_filename_component(
    WINDOWS_SDK_ROOT
    "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots;KitsRoot10]"
    ABSOLUTE
  )
  file(GLOB WINDOWS_SDK_BIN_DIRS "${WINDOWS_SDK_ROOT}/bin/10.*")
  list(SORT WINDOWS_SDK_BIN_DIRS COMPARE NATURAL ORDER DESCENDING)
  find_file(
    DXCOMPILER_DLL
    NAMES dxcompiler.dll
    PATHS ${WINDOWS_SDK_BIN_DIRS}
    PATH_SUFFIXES x64
    NO_DEFAULT_PATH
    DOC
      "Standalone HLSL compiler, loaded by KukiShaderCompiler to compile the shaders while the engine is built"
  )
  find_file(
    DXIL_DLL
    NAMES dxil.dll
    PATHS ${WINDOWS_SDK_BIN_DIRS}
    PATH_SUFFIXES x64
    NO_DEFAULT_PATH
    DOC
      "Signs compiled bytecode; unsigned bytecode is rejected outside developer mode"
  )
  # Fatal, where it was a warning when the shaders were compiled at run time: the engine is built
  # with their DXIL now, so without a compiler there is no engine to build.
  if(DXCOMPILER_DLL AND DXIL_DLL)
    message(STATUS "HLSL compiler: ${DXCOMPILER_DLL}")
  else()
    message(
      FATAL_ERROR
      "dxcompiler.dll or dxil.dll not found in the Windows SDK, and the engine's shaders are compiled with them while it is built. Install the Windows SDK."
    )
  endif()
endif()
## glfw
set(GLFW_BUILD_DOCS OFF CACHE BOOL "")
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "")
set(GLFW_BUILD_TESTS OFF CACHE BOOL "")
set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "")
set(GLFW_INSTALL ON CACHE BOOL "")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/glfw")
## json
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/json")
## kaitai-struct (C++ runtime)
set(BUILD_TESTS OFF CACHE BOOL "")
if(WIN32)
  set(STRING_ENCODING_TYPE WIN32API CACHE STRING "")
endif()
kuki_static_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/kaitai-struct")
## kaitai-image
kuki_static_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/kaitai-image")
## spdlog
set(SPDLOG_INSTALL ON CACHE BOOL "")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/spdlog")
## stb
#
# stb_image_resize2.h left the stb repository for one of its own in October 2026; stb keeps a
# frozen copy under `deprecated/` that will not be updated. Its repository has no LICENSE file of
# its own, and the header carries the same dual MIT/public-domain text as stb's, so the stb entry
# in the licences below stands for both.
add_library(stb INTERFACE)
target_include_directories(
  stb
  INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/external/stb"
    "${CMAKE_CURRENT_SOURCE_DIR}/external/stb_image_resize"
)
## tinyexr
add_library(
  tinyexr
  STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/external/tinyexr/deps/miniz/miniz.c"
)
target_include_directories(
  tinyexr
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/external/tinyexr"
    "${CMAKE_CURRENT_SOURCE_DIR}/external/tinyexr/deps/miniz"
)
## whereami
add_library(
  whereami
  STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/external/whereami/src/whereami.c"
)
target_include_directories(
  whereami
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/external/whereami/src/"
)
# targets to build
add_subdirectory(engine)
# The licence of everything that ships, gathered into one directory under one name each.
#
# Nearly every library here is used on terms that come to the same thing: do as you like, and keep
# this notice with whatever you give out. A binary carries no notices, so they are carried beside
# it -- installed with the engine, since it is the engine that the libraries are linked into and
# every game ships that.
#
# Copied at configure time from where each project keeps its own, so the text is theirs and is
# never a copy that could go stale in this repository. What is used only to build or to test is
# left out: nothing of googletest is in anything a user receives.
set(KUKI_LICENSE_DIR "${CMAKE_CURRENT_BINARY_DIR}/licenses")
set(
  KUKI_LICENSES
  "Kuki|LICENSE"
  "Assimp|external/assimp/LICENSE"
  "DirectX-Headers|external/DirectX-Headers/LICENSE"
  "GLFW|external/glfw/LICENSE.md"
  "GLM|external/glm/copying.txt"
  "Inter|assets/fonts/Inter-LICENSE.txt"
  "JSON for Modern C++|external/json/LICENSE.MIT"
  "Kaitai Struct|external/kaitai-struct/LICENSE"
  "spdlog|external/spdlog/LICENSE"
  "stb|external/stb/LICENSE"
  "tinyexr|external/tinyexr/LICENSE"
  "whereami|external/whereami/LICENSE.MIT"
)
foreach(entry ${KUKI_LICENSES})
  string(REPLACE "|" ";" entry "${entry}")
  list(GET entry 0 name)
  list(GET entry 1 file)
  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/${file}"
    "${KUKI_LICENSE_DIR}/${name}.txt"
    COPYONLY
  )
endforeach()
install(
  DIRECTORY "${KUKI_LICENSE_DIR}/"
  DESTINATION "${CMAKE_INSTALL_BINDIR}/licenses"
  COMPONENT KukiEngine
)
# googletest, for whichever tests are built: the engine's and the CLI's in `tests/`, and each game's
# beside it, through `kuki_add_game_tests`. Before the early return below, because a game in a
# repository of its own builds its tests against this one too -- and before the games, which link it.
if(${PROJECT_NAME_UPPER}_BUILD_TESTS)
  set(INSTALL_GTEST OFF CACHE BOOL "")
  # Static whatever the rest is. As a DLL gmock does not link here -- its mutex is not exported --
  # and a test framework has no reason to be shared with anything.
  kuki_static_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/external/googletest")
endif()
# The engine is all a game in a repository of its own takes from here. Such a game pins kuki as a
# submodule and adds it with `add_subdirectory` (see `template/`), and everything below -- the
# CLI, the games, the tests, the installer -- is this repository's own product, which the game
# would otherwise build, test and package as part of itself.
if(NOT PROJECT_IS_TOP_LEVEL)
  return()
endif()
# Before the games, whose tests are registered in their own directories: CTest reads the tests of a
# directory only where testing was enabled in it or above it.
if(${PROJECT_NAME_UPPER}_BUILD_TESTS)
  enable_testing()
endif()
add_subdirectory(cli)
if(${PROJECT_NAME_UPPER}_BUILD_GAMES)
  add_subdirectory(games)
  # The template, built as a game is so that a change to `cmake/KukiGame.cmake` or to the engine's
  # public surface that would break a new game breaks this build first. Its root CMakeLists.txt,
  # the one a game's own repository starts from, is the half that cannot be built here: it adds kuki.
  add_subdirectory(template/game)
endif()
if(${PROJECT_NAME_UPPER}_BUILD_TESTS)
  add_subdirectory(tests)
else()
  # What a configure with tests on left behind. Every preset shares one build directory, and CMake
  # neither rewrites nor removes the CTest files once testing is no longer enabled, so after a
  # configure with tests on, the preset's own (tests off) went on finding the old lists: the stale
  # `KukiTest` passed, and every compile-fail check failed building a target that was no longer
  # there. The root file is the one CTest starts from, and without it a directory with tests off
  # is what a fresh one is -- no tests, which the workflows' test step takes as success.
  file(
    REMOVE
    "${CMAKE_CURRENT_BINARY_DIR}/CTestTestfile.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/tests/CTestTestfile.cmake"
  )
endif()
# What Visual Studio runs on F5: the frontier, the game made entirely in code and the one a new
# game is modelled on, when the games are built.
if(WIN32 AND TARGET KukiFrontier)
  set_property(
    DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    PROPERTY VS_STARTUP_PROJECT "KukiFrontier"
  )
endif()
# installer
set(PROJECT_MAINTAINER "Mustafa Said Agca")
set(PROJECT_URL "https://github.com/msagca/kuki")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "A 3D ECS game engine")
set(CPACK_PACKAGE_HOMEPAGE_URL ${PROJECT_URL})
set(CPACK_PACKAGE_INSTALL_DIRECTORY ${PROJECT_NAME})
set(CPACK_PACKAGE_NAME ${PROJECT_NAME})
set(CPACK_PACKAGE_VENDOR ${PROJECT_MAINTAINER})
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
if(WIN32)
  # Inno Setup rather than NSIS, CPack's default on Windows: the GitHub runner's image ships Inno
  # Setup and not NSIS, so the release job builds the installer without installing anything first
  # (winget, which fetched NSIS there, had failed CI twice in a day fetching Ninja). Its script is
  # also the plainer one to extend, which the PATH needs (`cmake/installer_path.iss`). A normal
  # variable over the empty cache entry above, so a -DCPACK_GENERATOR still wins.
  if(NOT CPACK_GENERATOR)
    set(CPACK_GENERATOR INNOSETUP)
  endif()
  # CPack runs ISCC by name, from the PATH, where Inno Setup's own installer does not put it. Its
  # install location is in the registry instead: under HKLM for an installation for all users (the
  # runner's, by Chocolatey), under HKCU for one for the current user only. Inno Setup's installer
  # is 32-bit, so the HKLM key can be in either registry view.
  find_program(
    KUKI_INNOSETUP_COMPILER
    ISCC
    PATHS
      "[HKEY_LOCAL_MACHINE/SOFTWARE/Microsoft/Windows/CurrentVersion/Uninstall/Inno Setup 6_is1;InstallLocation]"
      "[HKEY_CURRENT_USER/SOFTWARE/Microsoft/Windows/CurrentVersion/Uninstall/Inno Setup 6_is1;InstallLocation]"
      REGISTRY_VIEW
      BOTH
    DOC "The Inno Setup compiler the Windows installer is built with."
  )
  if(KUKI_INNOSETUP_COMPILER)
    set(CPACK_INNOSETUP_EXECUTABLE ${KUKI_INNOSETUP_COMPILER})
  endif()
  set(CPACK_INNOSETUP_ARCHITECTURE x64)
  set(CPACK_INNOSETUP_USE_MODERN_WIZARD ON)
  # Kuki's, on Setup and, since Inno Setup's uninstaller is Setup copied, on the uninstaller and
  # its entry under Installed apps.
  set(CPACK_INNOSETUP_ICON_FILE "${KUKI_ICON}")
  set(CPACK_INNOSETUP_SETUP_AppPublisherURL ${PROJECT_URL})
  # Setup broadcasts the change when it finishes, so a terminal opened afterwards sees the PATH.
  set(CPACK_INNOSETUP_SETUP_ChangesEnvironment ON)
  # For all users, in Program Files, by default, with a dialog offering the current user alone
  # instead (`{autopf}`, CPack's default root, is then `%LOCALAPPDATA%\Programs`), which installs
  # without an administrator. The PATH script edits the machine's PATH or the user's to match.
  set(CPACK_INNOSETUP_SETUP_PrivilegesRequired admin)
  set(CPACK_INNOSETUP_SETUP_PrivilegesRequiredOverridesAllowed dialog)
  # The PATH, which CPack's Inno Setup generator has no option for; why is in the script.
  set(
    CPACK_INNOSETUP_EXTRA_SCRIPTS
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/installer_path.iss"
  )
elseif(APPLE)
  set(CPACK_BUNDLE_NAME ${PROJECT_NAME})
  set(CPACK_DMG_VOLUME_NAME ${PROJECT_NAME})
elseif(UNIX)
  set(CPACK_DEBIAN_PACKAGE_HOMEPAGE ${PROJECT_URL})
  set(CPACK_DEBIAN_PACKAGE_MAINTAINER ${PROJECT_MAINTAINER})
  set(CPACK_RPM_PACKAGE_LICENSE "MIT")
  set(CPACK_RPM_PACKAGE_URL ${PROJECT_URL})
endif()
include(CPackComponent)
# What the installer selects unless its user changes it: everything but the tests. Inno Setup ticks a
# component by default only when the selected setup type lists it, and CPack gives none a setup
# type of its own -- without this the wizard opened on the engine alone, CLI and games unticked.
cpack_add_install_type(Full DISPLAY_NAME "Full installation")
cpack_add_component(
  KukiEngine
  DISPLAY_NAME "Kuki Engine"
  DESCRIPTION "Engine core library."
  HIDDEN
)
# `kuki`, which starts a game's repository and builds and runs it there. Its own component so it can
# be left out, and selected by default: a game is not made on this engine without it.
cpack_add_component(
  KukiCli
  DISPLAY_NAME "Kuki CLI"
  DESCRIPTION
    "The kuki command: start a game with `kuki new`, then build, run and update it."
  INSTALL_TYPES Full
)
set(CPACK_COMPONENTS_ALL KukiEngine KukiCli)
# One entry per game rather than one for all of them, gathered under a group so they read as a set
# in the installer's tree. The names come from `games/CMakeLists.txt`, which discovers them, so a new
# game appears here by existing rather than by being listed.
if(${PROJECT_NAME_UPPER}_BUILD_GAMES AND KUKI_GAME_TARGETS)
  cpack_add_component_group(
    Games
    DISPLAY_NAME "Games"
    DESCRIPTION "Sample games built on the engine."
  )
  foreach(GAME_TARGET ${KUKI_GAME_TARGETS})
    # `KukiChess` reads as `Kuki Chess` in the tree, matching the two components above.
    string(
      REGEX REPLACE "^${PROJECT_NAME}"
      "${PROJECT_NAME} "
      GAME_DISPLAY_NAME
      "${GAME_TARGET}"
    )
    cpack_add_component(
      ${GAME_TARGET}
      DISPLAY_NAME "${GAME_DISPLAY_NAME}"
      DESCRIPTION "The ${GAME_DISPLAY_NAME} game and the assets it runs on."
      GROUP Games
      DEPENDS KukiEngine
      INSTALL_TYPES Full
    )
    list(APPEND CPACK_COMPONENTS_ALL ${GAME_TARGET})
    # A Start menu shortcut for each game installed, and a desktop one too when the wizard's
    # checkbox for it is ticked: the shortcuts follow the executable's component, so a game left
    # out gets none.
    list(APPEND CPACK_PACKAGE_EXECUTABLES ${GAME_TARGET} "${GAME_DISPLAY_NAME}")
    list(APPEND CPACK_CREATE_DESKTOP_LINKS ${GAME_TARGET})
  endforeach()
endif()
if(${PROJECT_NAME_UPPER}_BUILD_TESTS)
  cpack_add_component(
    KukiTest
    DISPLAY_NAME "Engine Tests"
    DESCRIPTION "Test binaries to verify engine functionality."
    DEPENDS KukiEngine
    DISABLED
  )
  list(APPEND CPACK_COMPONENTS_ALL KukiTest)
endif()
include(CPack)
