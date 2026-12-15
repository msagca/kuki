# The game. `kuki_add_game` (the engine's `cmake/KukiGame.cmake`) makes one executable with the
# engine linked in, stages the font beside it, and installs it.
file(
  GLOB_RECURSE CPP_SOURCES
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
kuki_add_game(MyGame SOURCES ${CPP_SOURCES} FONTS)
