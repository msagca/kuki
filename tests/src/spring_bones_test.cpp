#include <array>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <spring_bones.hpp>
using namespace kuki;
namespace {
constexpr float FRAME = 1.f / 60.f;
/// @brief A bone hanging 0.3 below its joint, as a lock of hair from the back of a head.
const glm::vec3 JOINT{.0f, 1.f, .0f};
const glm::vec3 REST{.0f, .7f, .0f};
constexpr float LENGTH = .3f;
auto Swing(SpringJoint &joint, const glm::vec3 &from, const glm::vec3 &rest, const SpringChain &chain, const float seconds, const int frames, std::span<const SpringSphere> spheres = {}) -> void {
  for (auto frame = 0; frame < frames; ++frame)
    StepSpring(joint, from, rest, LENGTH, chain, spheres, seconds);
}
} // namespace
TEST(SpringBones, StaysWhereThePoseHasItWhenNothingMoves) {
  SpringJoint joint;
  Swing(joint, JOINT, REST, {.gravity = .0f}, FRAME, 120);
  EXPECT_NEAR(glm::length(joint.position - REST), .0f, 1e-5f);
}
TEST(SpringBones, KeepsTheBonesLength) {
  SpringJoint joint;
  Swing(joint, JOINT, REST, {}, FRAME, 1);
  // The joint is carried a long way sideways at once, and the end is dragged after it.
  for (auto frame = 0; frame < 30; ++frame) {
    const auto from = JOINT + glm::vec3(.01f * static_cast<float>(frame), .0f, .0f);
    StepSpring(joint, from, REST + (from - JOINT), LENGTH, {}, {}, FRAME);
    EXPECT_NEAR(glm::length(joint.position - from), LENGTH, 1e-5f);
  }
}
TEST(SpringBones, TrailsBehindAJointThatMovesAndSettlesBack) {
  SpringJoint joint;
  const SpringChain chain{.gravity = .0f};
  Swing(joint, JOINT, REST, chain, FRAME, 1);
  // Carried to the right for a third of a second: the end hangs back, to the left of the pose.
  auto from = JOINT;
  for (auto frame = 0; frame < 20; ++frame) {
    from.x += .01f;
    StepSpring(joint, from, REST + (from - JOINT), LENGTH, chain, {}, FRAME);
  }
  EXPECT_LT(joint.position.x, from.x - .002f);
  // Then held still: it comes back to where the pose has it.
  Swing(joint, from, REST + (from - JOINT), chain, FRAME, 600);
  EXPECT_NEAR(glm::length(joint.position - (REST + (from - JOINT))), .0f, 1e-3f);
}
TEST(SpringBones, HangsLowerUnderGravityThanThePoseHoldsIt) {
  // A bone the pose holds out level sags towards the ground once it is let fall.
  SpringJoint joint;
  const glm::vec3 level{LENGTH, 1.f, .0f};
  Swing(joint, JOINT, level, {.stiffness = .05f, .gravity = 9.8f}, FRAME, 300);
  EXPECT_LT(joint.position.y, level.y - .01f);
  EXPECT_NEAR(glm::length(joint.position - JOINT), LENGTH, 1e-5f);
}
TEST(SpringBones, StaysOutOfASphere) {
  // The pose puts the end inside a sphere -- a ponytail laid into the back -- and the spring keeps
  // it at the sphere's edge, as far out as the chain is thick.
  SpringJoint joint;
  const SpringChain chain{.gravity = .0f, .radius = .02f};
  const std::array spheres{SpringSphere{{.0f, .7f, -.05f}, .1f}};
  Swing(joint, JOINT, REST, chain, FRAME, 60, spheres);
  EXPECT_GE(glm::length(joint.position - spheres[0].centre), .12f - 1e-4f);
  EXPECT_NEAR(glm::length(joint.position - JOINT), LENGTH, 1e-5f);
}
TEST(SpringBones, SwingsAlikeAtAnyFrameRate) {
  // The same swing, drawn at 60, 144 and 30 frames a second, ends in about the same place.
  const auto Run = [](const float seconds) {
    SpringJoint joint;
    const SpringChain chain{};
    StepSpring(joint, JOINT, REST, LENGTH, chain, {}, seconds);
    auto from = JOINT;
    const auto frames = static_cast<int>(.5f / seconds + .5f);
    for (auto frame = 0; frame < frames; ++frame) {
      from.z += .4f * seconds;
      StepSpring(joint, from, REST + (from - JOINT), LENGTH, chain, {}, seconds);
    }
    return joint.position - from;
  };
  const auto sixty = Run(1.f / 60.f);
  EXPECT_NEAR(glm::length(Run(1.f / 144.f) - sixty), .0f, .01f);
  EXPECT_NEAR(glm::length(Run(1.f / 30.f) - sixty), .0f, .01f);
}
TEST(SpringBones, HoldsStillWhileNoTimePasses) {
  SpringJoint joint;
  Swing(joint, JOINT, REST, {.gravity = .0f}, FRAME, 1);
  joint.previous = joint.position - glm::vec3(.05f, .0f, .0f);
  const auto before = joint.position;
  StepSpring(joint, JOINT, REST, LENGTH, {.gravity = .0f}, {}, .0f);
  EXPECT_EQ(joint.position, before);
}
