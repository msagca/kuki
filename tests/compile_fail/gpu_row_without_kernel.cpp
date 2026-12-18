// expect: a GPU archetype's row names no kernel
// A row nothing on the GPU knows how to move.
#include <world.hpp>
struct Pebble {
  float position[4];
};
static_assert(sizeof(kuki::GpuArchetype<Pebble>) > 0);
