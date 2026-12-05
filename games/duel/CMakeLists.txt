project(KukiDuel)
file(
  GLOB_RECURSE CPP_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
# The text on screen is drawn in the font. See `kuki_add_game`.
kuki_add_game(${PROJECT_NAME} SOURCES ${CPP_SOURCES} FONTS)
# The fighter, rigged and animated in one .blend and exported to `model/` beside the executable as
# one glTF with its skeleton and every clip. `tools/make_fighter.py` is what wrote the .blend.
kuki_add_blender_models(
  ${PROJECT_NAME}
  "${CMAKE_CURRENT_SOURCE_DIR}/src/model/fighter.blend"
  model
)
# The four stages, one .glb a part, exported to `stage/` beside the executable. `tools/make_stages.py`
# is what wrote the .blend.
kuki_add_blender_models(
  ${PROJECT_NAME}
  "${CMAKE_CURRENT_SOURCE_DIR}/src/model/stages.blend"
  stage
)
# The rules, which need no window: the same state and buttons give the same fight, which rollback
# stands on. See `kuki_add_game_tests`.
file(
  GLOB TEST_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
)
kuki_add_game_tests(
  ${PROJECT_NAME}
  SOURCES ${TEST_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/src/duel_sim.cpp"
)
# The fighters against what the game asks of them by name: the roster, the bones, the clips and the
# parts it recolours. See `kuki_add_blender_check`.
kuki_add_blender_check(
  DuelModels.Fighter
  "${CMAKE_CURRENT_SOURCE_DIR}/src/model/fighter.blend"
  "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_fighter.py"
  ARGS "${CMAKE_CURRENT_SOURCE_DIR}"
)
# Both .blend files against the scripts that write them, so a script changed and not run fails. See
# `kuki_add_blend_script_check`.
kuki_add_blend_script_check(
  DuelModels.FighterMatchesScript
  "${CMAKE_CURRENT_SOURCE_DIR}/src/model/fighter.blend"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_fighter.py"
)
kuki_add_blend_script_check(
  DuelModels.StagesMatchScript
  "${CMAKE_CURRENT_SOURCE_DIR}/src/model/stages.blend"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_stages.py"
)
