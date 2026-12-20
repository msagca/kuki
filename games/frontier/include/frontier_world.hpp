#pragma once
#include <component_traits.hpp>
#include <engine_archetypes.hpp>
#include <world.hpp>
namespace frontier {
/// @brief Which building a piece of the scene belongs to, by its place in the placement system's
/// list. The rules keep buildings by id and the scene keeps their meshes, and this is the join.
struct Structure {
  int id{-1};
};
/// @brief One part of a bird: which flock and which bird it is, and whether it is the body or a wing.
struct Wing {
  int flock{};
  int bird{};
  /// Nought for the body, minus one for the left wing and one for the right.
  int side{};
};
/// @brief Marks a part of somebody, which makes them entities of a kind of their own.
struct Limb {
  uint8_t unused{};
};
} // namespace frontier
KUKI_COMPONENT(frontier::Structure, 0);
KUKI_COMPONENT(frontier::Wing, 1);
KUKI_COMPONENT(frontier::Limb, 2);
namespace frontier {
/// @brief A building's mesh: drawn, and found again by its building when the building is removed.
using StructureObject = kuki::Archetype<kuki::Transform, kuki::Renderable, Structure>;
/// @brief A bird's body or one of its wings, posed by the flock system every frame.
using BirdObject = kuki::Archetype<kuki::Transform, kuki::Renderable, Wing>;
/// @brief The sky, and the light it and the ground throw on the scene.
using Lighting = kuki::Archetype<kuki::Transform, kuki::Sky, kuki::IndirectLighting>;
/// @brief How the picture is drawn, and the water's mirror: the sea is the one level surface. The
/// shade in the creases and the shallow focus are what make it read as a model on a table.
using Look = kuki::Archetype<kuki::Transform, kuki::Stylization, kuki::ScreenEffects, kuki::PlanarReflection, kuki::AmbientOcclusion, kuki::DepthOfField>;
/// @brief A part of a worker or a soldier, or what one carries, posed by the unit system every frame.
using UnitObject = kuki::Archetype<kuki::Transform, kuki::Renderable, Limb>;
using FrontierWorld = kuki::World<StructureObject, BirdObject, UnitObject, Lighting, Look>;
} // namespace frontier
