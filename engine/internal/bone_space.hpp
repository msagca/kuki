#pragma once
#include <application.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtx/quaternion.hpp>
#include <id.hpp>
#include <transform.hpp>
namespace kuki {
/// @brief Where the bones of a skeleton are as the frame has left them, for what turns them after the
/// pose: the inverse kinematics and the spring bones.
namespace bone_space {
  inline constexpr float EPSILON = 1e-6f;
  inline auto Local(const Transform &transform) -> glm::mat4 {
    return glm::translate(glm::mat4(1.f), transform.position) * glm::toMat4(transform.rotation) * glm::scale(glm::mat4(1.f), transform.scale);
  }
  /// @brief The turn part of a matrix that may also scale.
  ///
  /// Scaled the same along every axis, as anything with bones in it is, or the turn is only roughly
  /// this. A skeleton under a node that squeezes it one way would have bones whose lengths change as
  /// they turn, and no solver that only turns them is the answer to that.
  inline auto RotationOf(const glm::mat4 &matrix) -> glm::quat {
    glm::mat3 axes(matrix);
    for (auto column = 0; column < 3; ++column) {
      const auto length = glm::length(axes[column]);
      if (length > EPSILON)
        axes[column] /= length;
    }
    return glm::normalize(glm::quat_cast(axes));
  }
  inline auto PositionOf(const glm::mat4 &matrix) -> glm::vec3 {
    return glm::vec3(matrix[3]);
  }
  /// @brief Where an entity is in the world as its transforms stand now.
  ///
  /// Up through every parent, from what each one holds and not from its world matrix. Those were
  /// last made before the pose was written this frame and before the game moved anything, and a
  /// foot put down by them would be put down where the character was a frame ago.
  inline auto WorldOf(Application &app, const EntityID id) -> glm::mat4 {
    glm::mat4 world(1.f);
    for (auto at = id; at; at = app.GetEntityParent(at)) {
      const auto *transform = app.GetEntityComponent<Transform>(at);
      if (!transform)
        break;
      world = Local(*transform) * world;
    }
    return world;
  }
} // namespace bone_space
} // namespace kuki
