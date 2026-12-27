project(KukiChess)
file(
  GLOB_RECURSE CPP_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
# The board's rank and file labels are baked from the font at startup, and its materials are made
# in code. The engine and nothing else is linked.
kuki_add_game(${PROJECT_NAME} SOURCES ${CPP_SOURCES} FONTS)
# The rules, which need no window: what is legal, and which move a short one names. See
# `kuki_add_game_tests`.
file(
  GLOB TEST_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
)
kuki_add_game_tests(
  ${PROJECT_NAME}
  SOURCES ${TEST_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/src/board.cpp"
)
# Pieces, board and clock, modelled in one .blend and exported to `model/` beside the executable
# as one glTF a mesh. `Chess::Start` loads them by those names.
kuki_add_blender_models(
  ${PROJECT_NAME}
  "${CMAKE_CURRENT_SOURCE_DIR}/src/model/chess.blend"
  model
)
# The models against the names `SetupChess` loads them by. See `kuki_add_blender_check`.
kuki_add_blender_check(
  ChessModels.Names
  "${CMAKE_CURRENT_SOURCE_DIR}/src/model/chess.blend"
  "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_models.py"
  ARGS "${CMAKE_CURRENT_SOURCE_DIR}/src/chess.cpp"
)
