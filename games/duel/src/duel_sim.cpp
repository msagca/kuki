#include <algorithm>
#include <animation_system.hpp>
#include <animator_state.hpp>
#include <cmath>
#include <duel_sim.hpp>
#include <glm/geometric.hpp>
#include <model_asset.hpp>
#include <spdlog/spdlog.h>
using namespace kuki;
namespace duel {
namespace {
/// How close two figures may stand, and how far either may go from the middle of the floor.
constexpr float MIN_GAP = .75f;
constexpr float FLOOR_HALF = 6.f;
/// How far in front of itself a figure reaches with each, and how high off the floor it lands.
constexpr float PUNCH_REACH = 1.3f;
constexpr float PUNCH_HEIGHT = 1.45f;
constexpr float KICK_REACH = 1.5f;
constexpr float KICK_HEIGHT = 1.05f;
/// The tick of each clip on which the limb is out. The clips are keyed at thirty frames a second
/// and the game ticks at sixty, so these are twice the frame the pose is keyed on.
constexpr int PUNCH_TICK = 18;
constexpr int KICK_TICK = 24;
/// What each way of getting out of the way lets past. A crouch keeps its head below `CROUCH_TOP`,
/// so a punch, which lands at the chin, goes over it and a kick, at the waist, does not. A jump
/// carries its feet above `JUMP_CLEARANCE` from `JUMP_CLEAR_FROM` until `JUMP_CLEAR_UNTIL`, ticks of
/// its clip, so a kick thrown into that stretch goes under it and a punch still finds it: each
/// escape is beaten by the other blow. The ticks are where the feet cross that height on the way
/// up and down in `Jump` in `tools/make_fighter.py`, twice its frames, as `PUNCH_TICK` is: a tick
/// is judged by the pose at its end, so the stretch is the whole ticks that end with the feet up.
constexpr float CROUCH_TOP = 1.35f;
constexpr float JUMP_CLEARANCE = 1.15f;
constexpr int JUMP_CLEAR_FROM = 18;
constexpr int JUMP_CLEAR_UNTIL = 33;
static_assert(KICK_HEIGHT < CROUCH_TOP && CROUCH_TOP < PUNCH_HEIGHT, "a crouch has to duck the punch and not the kick");
static_assert(KICK_HEIGHT < JUMP_CLEARANCE && JUMP_CLEARANCE < PUNCH_HEIGHT, "a jump has to clear the kick and not the punch");
/// How far apart the unattended player wants to stand, and how often it throws a punch, in ticks.
constexpr float CLOSE_ENOUGH = 2.4f;
constexpr int PUNCH_EVERY = 150;
/// How many ticks of impacts are kept for whatever draws them to find. Far longer than a rollback
/// reaches, so that a blow thrown again is always found.
constexpr int64_t IMPACT_MEMORY = 300;
/// The buttons as the figure sees them: forwards is `Right` whichever way along the floor that is.
/// The keyboard is the same for both players, but a lunge is two taps forwards, and for the one
/// facing down the floor that is two taps of the other key.
auto Relative(const ButtonMask mask, const float facing) -> ButtonMask {
  if (facing >= 0.f)
    return mask;
  const auto left = mask >> Left & 1u;
  const auto right = mask >> Right & 1u;
  return (mask & ~(1u << Left | 1u << Right)) | left << Right | right << Left;
}
auto Go(const AnimatorController &controller, Animator &animator, const int state, const bool restart = false) -> void {
  if (restart || animator.state != state)
    Enter(animator, controller, state);
}
} // namespace
auto ScriptedButtons(const int player, const int64_t tick) -> ButtonMask {
  auto hash = static_cast<uint32_t>(tick / (6 + player)) * 2654435761u + static_cast<uint32_t>(player) * 40503u;
  hash ^= hash >> 15;
  ButtonMask mask = 0;
  // Forwards seven ticks in eight, whichever key that is for this figure.
  if ((hash & 7u) != 0)
    mask |= 1u << (player == 0 ? Right : Left);
  auto blow = static_cast<uint32_t>(tick) * 2246822519u + static_cast<uint32_t>(player) * 3266489917u;
  blow ^= blow >> 13;
  if (blow % 37u == 0)
    mask |= 1u << Punch;
  else if (blow % 41u == 1)
    mask |= 1u << Kick;
  return mask;
}
auto DuelStates() -> std::vector<AnimationState> {
  return {
    {.name = "idle", .clip = "Idle", .loop = true},
    {.name = "walk", .clip = "Walk", .loop = true},
    {.name = "back", .clip = "Walk", .loop = true, .speed = .7f},
    {.name = "lunge", .clip = "Walk", .speed = 2.2f, .fade = 3, .next = "idle"},
    {.name = "punch", .clip = "Punch", .fade = 3, .next = "idle", .events = {{PUNCH_TICK, "hit"}}},
    {.name = "kick", .clip = "Kick", .fade = 3, .next = "idle", .events = {{KICK_TICK, "hit"}}},
    {.name = "hit", .clip = "Hit", .fade = 2, .next = "idle"},
    {.name = "guard", .clip = "Guard", .loop = true, .fade = 3},
    // Back to the guard and not to standing, since the button that put it up is very likely still
    // held; if it is not, the guard is free and the next tick drops it.
    {.name = "block", .clip = "Block", .fade = 2, .next = "guard"},
    // Up and down in place: the clip lifts the hips and nothing travels, so where a figure stands
    // along the floor is where it lands.
    {.name = "jump", .clip = "Jump", .fade = 2, .next = "idle"},
    {.name = "crouch", .clip = "Crouch", .loop = true, .fade = 3},
  };
}
auto DuelController(const AssetID id) -> AnimatorController {
  AnimatorController controller(id);
  controller.states = DuelStates();
  controller.rootNode = ROOT_NODE;
  return controller;
}
auto RootSpace(const ModelAsset &model, const std::string_view rootNode) -> glm::mat3 {
  auto root = -1;
  for (size_t index = 0; index < model.nodes.size(); ++index)
    if (model.nodes[index].name == rootNode) {
      root = static_cast<int>(index);
      break;
    }
  if (root < 0)
    return glm::mat3(1.f);
  // From the node the root hangs from up to, but not including, the top one, which is the entity
  // itself: its place and turn are the game's to set, so only its size is kept.
  glm::mat4 between(1.f);
  auto node = model.nodes[root].parent;
  while (node >= 0 && model.nodes[node].parent >= 0) {
    between = model.nodes[node].transform * between;
    node = model.nodes[node].parent;
  }
  glm::mat3 scale(1.f);
  if (node >= 0) {
    const glm::mat3 top(model.nodes[node].transform);
    scale[0][0] = glm::length(top[0]);
    scale[1][1] = glm::length(top[1]);
    scale[2][2] = glm::length(top[2]);
  }
  return scale * glm::mat3(between);
}
DuelSim::DuelSim(const ModelAsset &model, const int tickRate, const glm::mat3 &rootSpace)
  : model(model), tickRate(tickRate), rootSpace(rootSpace), controller(DuelController()) {
  const std::vector<std::string> names{"left", "right", "punch", "kick", "guard", "jump", "crouch"};
  for (auto player = 0; player < PLAYERS; ++player) {
    auto &recognizer = gestures[player];
    punch = recognizer.Add("punch", "punch", names);
    kick = recognizer.Add("kick", "kick", names);
    lunge = recognizer.Add("lunge", "right right", names, 12);
    jump = recognizer.Add("jump", "jump", names);
    Enter(animators[player], controller, Idle);
  }
  fighters[0] = {.position = -1.6f, .previous = -1.6f, .facing = 1.f};
  fighters[1] = {.position = 1.6f, .previous = 1.6f, .facing = -1.f};
}
auto DuelSim::GetTick() const -> int64_t {
  return tick;
}
auto DuelSim::GetRootSpace() const -> const glm::mat3 & {
  return rootSpace;
}
auto DuelSim::GetFighter(const int player) const -> const Fighter & {
  return fighters[player];
}
auto DuelSim::GetAnimator(const int player) const -> const Animator & {
  return animators[player];
}
auto DuelSim::GetImpacts() -> std::vector<Impact> & {
  return impacts;
}
auto DuelSim::SetLogging(const bool value) -> void {
  logging = value;
}
auto DuelSim::IsFree(const Animator &animator) const -> bool {
  return animator.state == Idle || animator.state == Walk || animator.state == Back || animator.state == Guarding || animator.state == Crouching;
}
auto DuelSim::Avoids(const Animator &animator, const float height) const -> bool {
  if (animator.state == Crouching)
    return height > CROUCH_TOP;
  if (animator.state == Jumping)
    return height < JUMP_CLEARANCE && animator.stateTicks >= JUMP_CLEAR_FROM && animator.stateTicks < JUMP_CLEAR_UNTIL;
  return false;
}
auto DuelSim::Think(const int player) const -> ButtonMask {
  const auto &self = fighters[player];
  const auto distance = std::abs(fighters[1 - player].position - self.position);
  if (distance > CLOSE_ENOUGH)
    return 1u << (self.facing > 0.f ? Right : Left);
  if (distance < PUNCH_REACH && tick % PUNCH_EVERY == 0)
    return 1u << Punch;
  return 0;
}
auto DuelSim::Advance(const int64_t, const std::span<const ButtonMask> buttons, const bool replay) -> void {
  replaying = replay;
  // What the animations did this tick first, since that has already happened: travel, and any blow
  // that landed. Then what each figure starts next, which the animator takes up on the tick after.
  for (auto &animator : animators) {
    StepAnimator(animator, controller, model, tickRate);
    animator.rootDelta = rootSpace * animator.rootDelta;
  }
  std::array<ButtonMask, PLAYERS> held{};
  std::array<bool, PLAYERS> wantsPunch{}, wantsKick{}, wantsLunge{}, wantsJump{};
  for (auto player = 0; player < PLAYERS; ++player) {
    held[player] = Relative(static_cast<size_t>(player) < buttons.size() ? buttons[player] : 0u, fighters[player].facing);
    for (const auto id : gestures[player].Advance(held[player])) {
      wantsPunch[player] |= id == punch;
      wantsKick[player] |= id == kick;
      wantsLunge[player] |= id == lunge;
      wantsJump[player] |= id == jump;
    }
  }
  Step(0);
  Step(1);
  auto &left = fighters[0];
  auto &right = fighters[1];
  if (right.position - left.position < MIN_GAP) {
    const auto overlap = MIN_GAP - (right.position - left.position);
    left.position -= overlap * .5f;
    right.position += overlap * .5f;
  }
  for (auto &fighter : fighters)
    fighter.position = std::clamp(fighter.position, -FLOOR_HALF, FLOOR_HALF);
  for (auto player = 0; player < PLAYERS; ++player) {
    auto &animator = animators[player];
    if (!IsFree(animator))
      continue;
    const auto direction = static_cast<int>(held[player] >> Right & 1u) - static_cast<int>(held[player] >> Left & 1u);
    // A blow asked for while the guard is held is thrown, and the guard goes back up after it if the
    // button is still down: holding guard and tapping a blow is how to strike from behind it. The
    // guard itself wins over walking, so a figure on guard stands its ground. A crouch is the same:
    // a blow is thrown standing and the figure goes back down after it, and the crouch wins over
    // the guard, since the guard is how a player waits and the crouch is a choice made against a
    // blow seen coming. A jump is a press, as a blow is, and is seen through once begun.
    if (wantsLunge[player])
      Go(controller, animator, Lunge);
    else if (wantsKick[player])
      Go(controller, animator, Kicking);
    else if (wantsPunch[player])
      Go(controller, animator, Punching);
    else if (wantsJump[player])
      Go(controller, animator, Jumping);
    else if (held[player] >> Crouch & 1u)
      Go(controller, animator, Crouching);
    else if (held[player] >> Guard & 1u)
      Go(controller, animator, Guarding);
    else
      Go(controller, animator, direction > 0 ? Walk : direction < 0 ? Back : Idle);
  }
  ++tick;
}
auto DuelSim::Step(const int player) -> void {
  auto &fighter = fighters[player];
  fighter.previous = fighter.position;
  const auto &animator = animators[player];
  // The walk is the only clip there is for stepping, and it only goes forwards. Stepping back is
  // the same stride with the travel turned round.
  fighter.position += fighter.facing * animator.rootDelta.z * (animator.state == Back ? -1.f : 1.f);
  if (!Fired(animator, controller, "hit"))
    return;
  if (animator.state == Kicking)
    Strike(player, KICK_REACH, KICK_HEIGHT);
  else
    Strike(player, PUNCH_REACH, PUNCH_HEIGHT);
}
auto DuelSim::Strike(const int player, const float reach, const float height) -> void {
  auto &fighter = fighters[player];
  const auto &other = fighters[1 - player];
  auto &defender = animators[1 - player];
  const auto distance = std::abs(other.position - fighter.position);
  const auto inReach = distance <= reach;
  // A figure still reeling from a blow it guarded is still behind its guard, so a second blow in
  // quick succession is stopped too. Which way the guard faces is not asked: the figures cannot
  // pass each other (`MIN_GAP`), so every blow comes from in front.
  // A blow that goes over a crouch or under a jump touches nothing, and is a miss as one out of
  // reach is.
  const auto avoided = inReach && Avoids(defender, height);
  const auto blocked = inReach && !avoided && (defender.state == Guarding || defender.state == Blocking);
  const auto landed = inReach && !avoided && !blocked;
  if (logging && !replaying) {
    const auto *outcome = landed ? "hit" : "miss";
    if (blocked)
      outcome = "blocked";
    else if (avoided)
      outcome = "avoided";
    spdlog::info("[Duel] tick {}: fighter {} strikes at {:.2f} with reach {:.2f}: {}", tick, player, distance, reach, outcome);
  }
  const auto where = other.position - fighter.facing * .2f;
  // A tick run again finds its own record and writes over it, keeping whether it has been shown.
  auto found = std::ranges::find_if(impacts, [&](const Impact &impact) { return impact.tick == tick && impact.attacker == player; });
  if (found == impacts.end()) {
    impacts.push_back({.tick = tick, .attacker = player});
    found = std::prev(impacts.end());
  }
  found->hit = landed;
  found->blocked = blocked;
  found->x = where;
  found->height = height;
  std::erase_if(impacts, [this](const Impact &impact) { return impact.tick < tick - IMPACT_MEMORY; });
  // A blocked blow knocks the defender back, by the block clip's own travel as a hit's is, and holds
  // them for less time than one that landed. See `Block` in `tools/make_fighter.py`.
  if (blocked) {
    Go(controller, defender, Blocking, true);
    return;
  }
  if (!landed)
    return;
  ++fighter.hits;
  Go(controller, defender, Hit, true);
}
auto DuelSim::Save(std::vector<std::byte> &out) const -> void {
  StateWriter writer(out);
  writer.Write(tick);
  for (auto player = 0; player < PLAYERS; ++player) {
    const auto &fighter = fighters[player];
    writer.Write(fighter.position);
    writer.Write(fighter.previous);
    writer.Write(fighter.facing);
    writer.Write(static_cast<int32_t>(fighter.hits));
    SaveAnimatorTick(writer, animators[player]);
    const auto memory = gestures[player].GetMemory();
    writer.Write(memory.history);
    writer.Write(memory.count);
  }
}
auto DuelSim::Load(const std::span<const std::byte> in) -> void {
  StateReader reader(in);
  tick = reader.Read<int64_t>();
  for (auto player = 0; player < PLAYERS; ++player) {
    auto &fighter = fighters[player];
    fighter.position = reader.Read<float>();
    fighter.previous = reader.Read<float>();
    fighter.facing = reader.Read<float>();
    fighter.hits = reader.Read<int32_t>();
    LoadAnimatorTick(reader, animators[player]);
    GestureRecognizer::Memory memory;
    memory.history = reader.Read<std::array<ButtonMask, GestureRecognizer::HISTORY>>();
    memory.count = reader.Read<int64_t>();
    gestures[player].SetMemory(memory);
  }
  if (!reader.Ok())
    spdlog::error("[Duel] A snapshot ran out before the state did");
}
} // namespace duel
