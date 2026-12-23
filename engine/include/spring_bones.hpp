#pragma once
#include <cstddef>
#include <cstdint>
#include <fixed_string.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/gtc/quaternion.hpp>
#include <id.hpp>
#include <kuki_engine_export.h>
#include <span>
namespace kuki {
class Application;
struct Animator;
struct ModelAsset;
struct Rig;
/// @brief A chain of bones that swing after the body that carries them: a ponytail, a scarf's end,
/// a belt's tails, a beard.
///
/// Named by its top bone. That bone swings, and so does its first child, and that one's, down to a
/// bone with no child, which swings nothing and only marks where the last one ends: a chain of three
/// swinging bones is four. The chain hangs from whatever the top bone's parent is, which the clips
/// move; the chain's own bones are turned only by the spring, whatever the clips say of them.
///
/// Each joint's end is a point with a little weight (Verlet integration, as Jakobsen's cloth): it
/// keeps going the way it was going, is drawn back towards where the pose would put it by
/// `stiffness`, loses `drag` of its speed, falls by `gravity`, is pushed out of the animator's
/// `SpringCollider` spheres, and is then put back at the bone's length from the joint. The bone is
/// turned to point at it. So hair trails behind a head that turns, flies out on a jump and settles
/// back into the shape the model gave it.
///
/// It is drawing, not rules: solved in `AnimationSystem::LateUpdate` after the goals, from the
/// frame's own length, and never read by a tick. A chain may not hang from another chain's bones.
struct SpringChain {
  FixedString<64> bone;
  /// @brief How much of the way back to the pose a joint's end goes in a sixtieth of a second, from
  /// none (it only falls and swings) to all (it is held as the pose has it).
  float stiffness{.1f};
  /// @brief How much of its speed a joint's end loses in a sixtieth of a second: low for a light
  /// ribbon that keeps swinging, high for a heavy braid that settles at once.
  float drag{.15f};
  /// @brief How hard it falls, in metres a second a second.
  float gravity{4.f};
  /// @brief How thick the chain is, kept that far outside the colliders.
  float radius{.02f};
  /// @brief Whether what slows the chain is the body it is part of and not the air around it: flesh, a
  /// heavy belly, a pouch strapped tight.
  ///
  /// Hair and cloth lose their speed to the air, so they trail behind a body that moves on evenly, and
  /// further the faster it goes. Flesh loses its to the body: carried along evenly it lies as the pose has
  /// it however fast that is, and only a start, a stop, a turn or a landing sets it swinging.
  bool carried{};
  /// @brief The furthest a joint swings from the pose, in degrees. Half a turn, the default, is any way at
  /// all; flesh gives a few degrees and no more, however hard the landing.
  float limit{180.f};
};
/// @brief A sphere spring chains stay out of: a head, a chest. It turns and moves with `bone`, and
/// `offset` is where its centre is from the bone's joint, in the animator entity's own axes as the
/// model was built (as `IKGoal::axis`), whatever way the bone itself lies.
struct SpringCollider {
  FixedString<64> bone;
  glm::vec3 offset{};
  float radius{.1f};
};
/// @brief How many chains and colliders one animator can have.
inline constexpr size_t MAX_SPRING_CHAINS = 8;
inline constexpr size_t MAX_SPRING_COLLIDERS = 6;
/// @brief A sphere in the world, for `StepSpring`.
struct SpringSphere {
  glm::vec3 centre{};
  float radius{};
};
/// @brief One swinging bone as the rig keeps it from frame to frame.
struct SpringJoint {
  EntityID bone{EntityID::Invalid};
  /// @brief The node that marks where the bone ends: the next joint's bone, or the chain's last node.
  EntityID end{EntityID::Invalid};
  /// @brief Which of the animator's chains it is in.
  uint32_t chain{};
  /// @brief Where its end is, and where it was a step before: its speed, to Verlet integration.
  glm::vec3 position{};
  glm::vec3 previous{};
  /// @brief Where the joint itself was last frame, to tell a jump of the whole figure from a swing.
  glm::vec3 joint{};
  /// @brief How fast the joint itself was moving, in units a second, and how fast its end moved beside
  /// it. For a carried chain, which swings by how the first changes.
  glm::vec3 carry{};
  glm::vec3 swing{};
  /// @brief Whether `carry` is known: not until the joint has been seen to move.
  bool paced{};
  /// @brief The rotation the pose gave the bone, and the one the spring left. As `IKHeld`: when a bone
  /// still has the spring's rotation the next frame, no clip has put it back, and it is put back
  /// here, so that the spring works from the pose and not from its own last answer.
  glm::quat posed{1.f, .0f, .0f, .0f};
  glm::quat solved{1.f, .0f, .0f, .0f};
  bool settled{};
};
/// @brief Moves one joint's end by `seconds`: on from where it was going, back towards `rest`,
/// down by gravity, out of the spheres and back to `length` from `joint`.
///
/// Stepped a sixtieth of a second at a time, the last step shorter, and `stiffness` and `drag`
/// taken as what they do in a sixtieth, so a chain swings alike at any frame rate. A carried chain is
/// moved by speeds and not by how far things went last frame, which a frame longer than the one before
/// would take for a jolt. Keeps `joint` in the `SpringJoint` for the next frame. Free of the
/// application so a test can run it.
KUKI_ENGINE_API auto StepSpring(SpringJoint &, const glm::vec3 &joint, const glm::vec3 &rest, const float length, const SpringChain &, std::span<const SpringSphere>, const float seconds) -> void;
/// @brief Swings an animator's spring chains for a frame `seconds` long, from the pose as the frame
/// has left it, the goals' turns included.
///
/// A figure that moves further in a frame than a chain could follow -- placed somewhere else, or a
/// new match begun -- starts its chains again from the pose rather than flinging them after it.
KUKI_ENGINE_API auto ApplySpringBones(Application &, const EntityID, const Animator &, Rig &, const ModelAsset &, const float seconds) -> void;
/// @brief Puts back the pose's rotation wherever the springs' is still on a bone, and forgets the
/// chains, so they start again from the pose when next swung. For springs turned off.
KUKI_ENGINE_API auto UndoSpringBones(Application &, Rig &) -> void;
} // namespace kuki
