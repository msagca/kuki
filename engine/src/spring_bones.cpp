#include <algorithm>
#include <animator.hpp>
#include <application.hpp>
#include <bone_space.hpp>
#include <cmath>
#include <fixed_vector.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtx/quaternion.hpp>
#include <model_asset.hpp>
#include <rig.hpp>
#include <spring_bones.hpp>
#include <string_view>
#include <transform.hpp>
namespace kuki {
namespace {
  using bone_space::EPSILON;
  using bone_space::Local;
  using bone_space::PositionOf;
  using bone_space::RotationOf;
  using bone_space::WorldOf;
  /// @brief The step a chain is swung in: `stiffness` and `drag` say what they do in one.
  constexpr float STEP = 1.f / 60.f;
  /// @brief How far a joint may move in one frame before its chain is taken to have been put
  /// somewhere rather than carried there, and starts again from the pose. Further than a fighter's
  /// head goes in a frame of any blow, nearer than a new match puts them.
  constexpr float TELEPORT = .5f;
  /// @brief Which chains an animator asks for, as one number: when it changes, the rig's joints are
  /// found again. Their names are all that decides which joints there are; the numbers of a chain
  /// are read every frame and can change freely.
  auto ChainsKey(const Animator &animator) -> uint64_t {
    if (animator.springs.empty())
      return 0;
    auto hash = 14695981039346656037ull;
    for (const auto &chain : animator.springs) {
      for (const auto letter : chain.bone.View())
        hash = (hash ^ static_cast<unsigned char>(letter)) * 1099511628211ull;
      hash = (hash ^ 0xff) * 1099511628211ull;
    }
    return hash | 1;
  }
  auto Node(const ModelAsset &model, const std::string_view name) -> int {
    for (size_t node = 0; node < model.nodes.size(); ++node)
      if (model.nodes[node].name == name)
        return static_cast<int>(node);
    return -1;
  }
  auto EntityOf(const Rig &rig, const int node) -> EntityID {
    return node >= 0 && node < static_cast<int>(rig.nodes.size()) ? rig.nodes[node] : EntityID::Invalid;
  }
  /// @brief The joints of every chain, top down. Done when the chains change, never in a frame that
  /// only swings them.
  auto FindJoints(Application &app, const Animator &animator, Rig &rig, const ModelAsset &model) -> void {
    for (uint32_t chain = 0; chain < animator.springs.size(); ++chain)
      for (auto node = Node(model, animator.springs[chain].bone.View()); node >= 0 && !model.nodes[node].children.empty();) {
        const auto child = static_cast<int>(model.nodes[node].children.front());
        const auto bone = EntityOf(rig, node);
        const auto *transform = app.GetEntityComponent<Transform>(bone);
        if (!transform || !EntityOf(rig, child))
          break;
        rig.springs.push_back({.bone = bone, .end = EntityOf(rig, child), .chain = chain, .posed = transform->rotation, .solved = transform->rotation});
        node = child;
      }
  }
  auto KeepLength(SpringJoint &joint, const glm::vec3 &from, const glm::vec3 &rest, const float length) -> void {
    const auto reach = joint.position - from;
    const auto distance = glm::length(reach);
    joint.position = distance > EPSILON ? from + reach * (length / distance) : rest;
  }
  auto PushOut(SpringJoint &joint, const glm::vec3 &rest, const float radius, const std::span<const SpringSphere> spheres) -> void {
    for (const auto &sphere : spheres) {
      const auto away = joint.position - sphere.centre;
      const auto distance = glm::length(away);
      const auto clear = sphere.radius + radius;
      if (distance >= clear)
        continue;
      const auto out = distance > EPSILON ? away / distance : glm::normalize(rest - sphere.centre + glm::vec3(.0f, EPSILON, .0f));
      joint.position = sphere.centre + out * clear;
    }
  }
  /// @brief Brings the end back to within `limit` degrees of the pose, on the side it had swung to.
  auto KeepWithin(SpringJoint &joint, const glm::vec3 &from, const glm::vec3 &rest, const float length, const float limit) -> void {
    if (limit >= 180.f || length <= EPSILON)
      return;
    const auto posed = (rest - from) / length;
    const auto swung = (joint.position - from) / length;
    const auto most = glm::radians(std::max(limit, .0f));
    const auto along = glm::dot(posed, swung);
    if (along >= std::cos(most))
      return;
    const auto aside = swung - posed * along;
    const auto distance = glm::length(aside);
    joint.position = distance > EPSILON ? from + (posed * std::cos(most) + aside / distance * std::sin(most)) * length : rest;
  }
  /// @brief A carried chain's step, worked out beside the moving joint: a change of the joint's speed is
  /// the end's to catch up with, and an even speed is nothing to it.
  auto StepCarried(SpringJoint &joint, const glm::vec3 &from, const glm::vec3 &rest, const float length, const SpringChain &chain, const std::span<const SpringSphere> spheres, const float seconds) -> void {
    const auto carry = (from - joint.joint) / seconds;
    joint.swing -= carry - joint.carry;
    joint.carry = carry;
    joint.position += from - joint.joint;
    const auto steps = std::max(1, static_cast<int>(std::ceil(seconds / STEP - 1e-3f)));
    const auto step = seconds / static_cast<float>(steps);
    const auto share = step / STEP;
    const auto keep = std::pow(1.f - std::clamp(chain.drag, .0f, 1.f), share);
    // As a push on the speed, `stiffness` in a sixtieth, so it swings as fast in shorter steps.
    const auto pull = std::clamp(chain.stiffness, .0f, 1.f) / STEP * share;
    const glm::vec3 fall{.0f, -chain.gravity * step, .0f};
    for (auto i = 0; i < steps; ++i) {
      joint.swing = joint.swing * keep + (rest - joint.position) * pull + fall;
      const auto before = joint.position;
      joint.position += joint.swing * step;
      PushOut(joint, rest, chain.radius, spheres);
      KeepLength(joint, from, rest, length);
      KeepWithin(joint, from, rest, length, chain.limit);
      // What the length, the limit or a sphere stopped is gone from its speed too.
      joint.swing = (joint.position - before) / step;
    }
    joint.previous = joint.position;
  }
} // namespace
auto StepSpring(SpringJoint &joint, const glm::vec3 &from, const glm::vec3 &rest, const float length, const SpringChain &chain, const std::span<const SpringSphere> spheres, const float seconds) -> void {
  if (!joint.settled) {
    joint.position = rest;
    joint.previous = rest;
    joint.settled = true;
    joint.joint = from;
    joint.carry = joint.swing = glm::vec3(.0f);
    joint.paced = false;
  }
  if (chain.carried && seconds > .0f) {
    // How fast the joint goes is not known until it has been seen in two places, and to take it for
    // standing still until then would be a jolt.
    if (!joint.paced)
      joint.carry = (from - joint.joint) / seconds;
    joint.paced = joint.paced || from != joint.joint;
    StepCarried(joint, from, rest, length, chain, spheres, seconds);
    joint.joint = from;
    return;
  }
  joint.joint = from;
  if (seconds > .0f) {
    const auto steps = std::max(1, static_cast<int>(std::ceil(seconds / STEP - 1e-3f)));
    const auto step = seconds / static_cast<float>(steps);
    const auto share = step / STEP;
    const auto keep = std::pow(1.f - std::clamp(chain.drag, .0f, 1.f), share);
    const auto pull = 1.f - std::pow(1.f - std::clamp(chain.stiffness, .0f, 1.f), share);
    const auto fall = glm::vec3(.0f, -chain.gravity, .0f) * step * step;
    for (auto i = 0; i < steps; ++i) {
      const auto moving = (joint.position - joint.previous) * keep;
      joint.previous = joint.position;
      joint.position += moving + (rest - joint.position) * pull + fall;
      PushOut(joint, rest, chain.radius, spheres);
      KeepLength(joint, from, rest, length);
      KeepWithin(joint, from, rest, length, chain.limit);
    }
    return;
  }
  PushOut(joint, rest, chain.radius, spheres);
  KeepLength(joint, from, rest, length);
  KeepWithin(joint, from, rest, length, chain.limit);
}
auto ApplySpringBones(Application &app, const EntityID self, const Animator &animator, Rig &rig, const ModelAsset &model, const float seconds) -> void {
  if (const auto key = ChainsKey(animator); key != rig.springKey) {
    UndoSpringBones(app, rig);
    FindJoints(app, animator, rig, model);
    rig.springKey = key;
  }
  if (rig.springs.empty())
    return;
  FixedVector<SpringSphere, MAX_SPRING_COLLIDERS> spheres;
  for (const auto &collider : animator.colliders) {
    const auto node = Node(model, collider.bone.View());
    const auto bone = EntityOf(rig, node);
    if (!bone)
      continue;
    // The offset is in the figure's terms and wanted in the bone's: taken back through every node
    // between the two as the model was built, as an aimed goal's axis is.
    glm::quat bind{1.f, .0f, .0f, .0f};
    for (auto at = node; at >= 0 && EntityOf(rig, at) != self; at = model.nodes[at].parent)
      bind = RotationOf(model.nodes[at].transform) * bind;
    const auto world = WorldOf(app, bone);
    // Scaled with the skeleton, as the bones' lengths are.
    const auto scale = glm::length(glm::vec3(world[0]));
    spheres.push_back({PositionOf(world * glm::translate(glm::mat4(1.f), glm::inverse(bind) * collider.offset)), collider.radius * scale});
  }
  // Top down, chain by chain: each joint turned before the next is found where that leaves it.
  for (auto &joint : rig.springs) {
    auto *transform = app.GetEntityComponent<Transform>(joint.bone);
    const auto *end = app.GetEntityComponent<Transform>(joint.end);
    if (!transform || !end || joint.chain >= animator.springs.size())
      continue;
    if (transform->rotation == joint.solved)
      transform->rotation = joint.posed;
    joint.posed = transform->rotation;
    const auto world = WorldOf(app, joint.bone);
    const auto from = PositionOf(world);
    const auto rest = PositionOf(world * Local(*end));
    const auto length = glm::length(rest - from);
    if (joint.settled && glm::length(from - joint.joint) > TELEPORT)
      joint.settled = false;
    StepSpring(joint, from, rest, length, animator.springs[joint.chain], spheres, seconds);
    const auto posed = rest - from;
    const auto swung = joint.position - from;
    if (length > EPSILON && glm::length(swung) > EPSILON) {
      // The turn from where the pose points the bone to where its end has swung, made in the world
      // and carried into the parent's frame, in front of the bone's own rotation there.
      const auto turn = glm::rotation(glm::normalize(posed), glm::normalize(swung));
      const auto parent = RotationOf(WorldOf(app, app.GetEntityParent(joint.bone)));
      transform->rotation = glm::normalize(glm::inverse(parent) * turn * parent * transform->rotation);
      app.MarkTransformDirty(joint.bone);
    }
    joint.solved = transform->rotation;
  }
}
auto UndoSpringBones(Application &app, Rig &rig) -> void {
  for (const auto &joint : rig.springs)
    if (auto *transform = app.GetEntityComponent<Transform>(joint.bone); transform && transform->rotation == joint.solved) {
      transform->rotation = joint.posed;
      app.MarkTransformDirty(joint.bone);
    }
  rig.springs.clear();
  rig.springKey = 0;
}
} // namespace kuki
