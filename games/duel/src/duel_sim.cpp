#include <algorithm>
#include <animation_system.hpp>
#include <animator_state.hpp>
#include <cmath>
#include <duel_sim.hpp>
#include <glm/geometric.hpp>
#include <model_asset.hpp>
#include <numeric>
#include <random.hpp>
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
/// How far apart the unattended player wants to stand: past this it closes in, and it steps back
/// inside a punch's reach when nothing else is worth doing there.
constexpr float CLOSE_ENOUGH = 2.4f;
/// How far past a blow's reach the other may be for a lunge to bring it into reach.
constexpr float LUNGE_GAIN = .8f;
/// How long a decision is held, so the guard does not flicker: a new one is taken sooner only for a
/// blow seen coming or an opening, never just because the moment passed.
constexpr int HOLD_TICKS = 6;
/// How far each count of the habit model fades at each new one, and how likely a blow next has to
/// look before the unattended player guards against it unseen.
constexpr float HABIT_FADE = .9f;
constexpr float EXPECTED_BLOW = .3f;
/// How much has to have been counted after something before the model is trusted to guess.
constexpr float HABIT_EVIDENCE = 2.f;
/// How much an outcome moves an option's weight, within what bounds, and for how long after a
/// choice an outcome is still its doing.
constexpr float LEARNING_RATE = .25f;
constexpr float LOWEST_WEIGHT = .1f;
constexpr float HIGHEST_WEIGHT = 4.f;
constexpr int64_t CREDIT_TICKS = 40;
/// What each outcome is worth to the choice behind it: a blow landed or turned aside is good, one
/// taken is bad, and one thrown that touched nothing is a little bad.
constexpr float LANDED = 1.f;
constexpr float DEFENDED = 1.f;
constexpr float TAKEN = -1.f;
constexpr float WASTED = -.5f;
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
auto HabitOf(const int state) -> Habit {
  switch (state) {
  case Walk:
  case Lunge:
    return Habit::Forward;
  case Back:
    return Habit::Retreat;
  case Punching:
    return Habit::Punch;
  case Kicking:
    return Habit::Kick;
  case Guarding:
  case Blocking:
    return Habit::Guard;
  case Jumping:
    return Habit::Jump;
  case Crouching:
    return Habit::Crouch;
  default:
    return Habit::Still;
  }
}
auto BandOf(const float distance) -> int {
  return distance <= PUNCH_REACH ? 0 : distance <= KICK_REACH + LUNGE_GAIN ? 1
                                                                           : 2;
}
auto Index(const auto value) -> size_t {
  return static_cast<size_t>(value);
}
/// @brief The share of a habit model's row that is one thing, or nought where the row is empty.
auto Share(const std::array<float, HABITS> &row, const Habit habit) -> float {
  const auto total = std::accumulate(row.begin(), row.end(), .0f);
  return total > .0f ? row[Index(habit)] / total : .0f;
}
/// @brief How long a state's clip lasts, in ticks of the rules.
auto ClipTicks(const ModelAsset &model, const AnimationState &state, const int tickRate) -> int {
  for (const auto &clip : model.animations)
    if (clip.name == state.clip && clip.ticksPerSecond > .0f)
      return std::max(1, static_cast<int>(std::ceil(clip.duration / clip.ticksPerSecond * static_cast<float>(tickRate) / state.speed)));
  return 1;
}
/// @brief How far the root travels along the floor in a tick of a looping clip, from its first key
/// to its last.
auto TravelPerTick(const ModelAsset &model, const std::string_view name, const glm::mat3 &rootSpace, const int tickRate) -> float {
  for (const auto &clip : model.animations) {
    if (clip.name != name || clip.ticksPerSecond <= .0f || clip.duration <= .0f)
      continue;
    for (const auto &channel : clip.channels)
      if (channel.nodeName == ROOT_NODE && channel.positions.size() > 1) {
        const auto travel = rootSpace * (channel.positions.back().value - channel.positions.front().value);
        return std::abs(travel.z) / (clip.duration / clip.ticksPerSecond * static_cast<float>(tickRate));
      }
  }
  return .0f;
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
    {.name = "back", .clip = "WalkBack", .loop = true},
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
  const auto states = DuelStates();
  for (size_t state = 0; state < states.size() && state < stateTicks.size(); ++state)
    stateTicks[state] = ClipTicks(model, states[state], tickRate);
  retreatSpeed = TravelPerTick(model, "WalkBack", rootSpace, tickRate);
  for (auto player = 0; player < PLAYERS; ++player) {
    auto &brain = brains[player];
    for (auto &situation : brain.weights)
      situation.fill(1.f);
    // Until it has seen anything, the other is where it starts and doing nothing.
    brain.seen.fill({.state = Idle, .position = fighters[1 - player].position});
  }
}
auto DuelSim::SetReaction(const int ticks) -> void {
  reaction = std::clamp(ticks, 1, SIGHT_MEMORY - 2);
}
auto DuelSim::GetReaction() const -> int {
  return reaction;
}
auto DuelSim::GetBrain(const int player) const -> const Brain & {
  return brains[player];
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
  const auto &brain = brains[player];
  const auto forward = 1u << (fighters[player].facing > 0.f ? Right : Left);
  const auto backward = 1u << (fighters[player].facing > 0.f ? Left : Right);
  // How far into the decision this tick is: a blow or a jump is a press, on its first tick alone, so
  // the next one is a press too; a lunge is two taps forwards.
  const auto into = tick - brain.since;
  switch (brain.option) {
  case Option::Guard:
    return 1u << Guard;
  case Option::Retreat:
    return backward;
  case Option::Duck:
    return 1u << Crouch;
  case Option::Jump:
    return into == 0 ? 1u << Jump : 0u;
  case Option::Punch:
    return into == 0 ? 1u << Punch : 0u;
  case Option::Kick:
    return into == 0 ? 1u << Kick : 0u;
  case Option::Lunge:
    return into == 0 || into == 2 ? forward : 0u;
  case Option::Approach:
    return forward;
  default:
    return 0;
  }
}
auto DuelSim::Plan(const int player) -> void {
  auto &brain = brains[player];
  const auto &self = fighters[player];
  const auto &other = fighters[1 - player];
  const auto &own = animators[player];
  // What it sees now, which is what happened a reaction ago: the other's state, how far into it and
  // where it stood. Its own state it knows at once.
  brain.seen[Index(tick % SIGHT_MEMORY)] = {.state = animators[1 - player].state, .stateTicks = animators[1 - player].stateTicks, .position = other.position};
  const auto &sight = brain.seen[Index((tick - reaction + SIGHT_MEMORY) % SIGHT_MEMORY)];
  const auto distance = std::abs(sight.position - self.position);
  const auto band = BandOf(distance);
  // How far into its state the other is by now, as far as can be told from what was seen.
  const auto elapsed = sight.stateTicks + reaction;
  const auto left = stateTicks[Index(sight.state)] - elapsed;
  const auto free = IsFree(own);
  // A blow seen coming, and how long until it lands; or, with none seen, one the habits say is next.
  auto incoming = -1;
  auto blowTicks = 0;
  auto blowReach = .0f;
  if ((sight.state == Punching && elapsed < PUNCH_TICK) || (sight.state == Kicking && elapsed < KICK_TICK)) {
    incoming = sight.state;
    blowTicks = (sight.state == Punching ? PUNCH_TICK : KICK_TICK) - elapsed;
    blowReach = sight.state == Punching ? PUNCH_REACH : KICK_REACH;
  }
  // Counted each time the other changes what it does, after what it did before: what it tends to
  // do next. Counting every tick instead would fill every row with standing still.
  if (const auto seenNow = HabitOf(sight.state); seenNow != brain.lastHabit) {
    auto &counts = brain.habits[Index(band)][Index(brain.lastHabit)];
    for (auto &count : counts)
      count *= HABIT_FADE;
    counts[Index(seenNow)] += 1.f;
    brain.lastHabit = seenNow;
  }
  const auto &row = brain.habits[Index(band)][Index(brain.lastHabit)];
  const auto expectPunch = Share(row, Habit::Punch);
  const auto expectKick = Share(row, Habit::Kick);
  // Only from someone free to throw one: a figure still in a blow, a stagger or a jump cannot start
  // another, and guarding against it then is guarding against nothing.
  const auto otherFree = sight.state == Idle || sight.state == Walk || sight.state == Back || sight.state == Guarding;
  const auto seenEnough = std::accumulate(row.begin(), row.end(), .0f) >= HABIT_EVIDENCE;
  // A guard can go up straight from a block, so a guess is made then too.
  const auto canGuard = free || own.state == Blocking;
  const auto expected = incoming < 0 && otherFree && seenEnough && distance <= KICK_REACH && expectPunch + expectKick > EXPECTED_BLOW && canGuard;
  if (expected) {
    // Only that one is coming, not when: it may have begun a reaction ago and be about to land, so
    // nothing slower than a guard is trusted against it.
    incoming = expectPunch >= expectKick ? Punching : Kicking;
    blowTicks = 1;
    blowReach = incoming == Punching ? PUNCH_REACH : KICK_REACH;
  }
  auto situation = Situation::Neutral;
  if (incoming >= 0 && distance <= blowReach + .1f)
    situation = Situation::Threat;
  else if (free && left > 0 && (sight.state == Hit || ((sight.state == Punching || sight.state == Kicking || sight.state == Jumping) && incoming < 0)))
    situation = Situation::Opening;
  else if (free && sight.state == Crouching)
    situation = Situation::Opening;
  // Held unless something urgent has come up: a blow, or an opening, it was not already answering.
  const auto urgent = situation != Situation::Neutral && situation != brain.situation;
  if (tick < brain.until && !urgent)
    return;
  // Each option, weighted by how well it suits the moment, times how well it has gone before; nought
  // where it cannot work. A blow thrown has to land before the other is free again, and an escape
  // has to be in place before the blow lands.
  std::array<float, OPTIONS> fit{};
  const auto Fit = [&](const Option option, const float value) { fit[Index(option)] = value; };
  const auto punchLands = PUNCH_TICK + 1;
  const auto kickLands = KICK_TICK + 1;
  switch (situation) {
  case Situation::Threat: {
    const auto inTime = blowTicks >= 1;
    if (inTime && (free || own.state == Guarding || own.state == Blocking))
      Fit(Option::Guard, 1.f);
    if (inTime && incoming == Punching && free)
      Fit(Option::Duck, 1.f);
    // Feet up when the kick lands: a jump begun next tick is `blowTicks - 1` into its clip then.
    if (incoming == Kicking && free && blowTicks - 1 >= JUMP_CLEAR_FROM && blowTicks - 1 < JUMP_CLEAR_UNTIL)
      Fit(Option::Jump, 1.f);
    if (free && distance + retreatSpeed * static_cast<float>(blowTicks) > blowReach + .05f)
      Fit(Option::Retreat, .7f);
    break;
  }
  case Situation::Opening: {
    const auto busy = sight.state == Crouching ? 1 << 20 : left;
    const auto lunge = stateTicks[Lunge];
    // What beats the other's posture: a kick goes under a crouch's head only if it is a kick, and a
    // jump is answered with a punch, which its feet cannot clear.
    if (distance <= PUNCH_REACH && busy > punchLands && sight.state != Crouching)
      Fit(Option::Punch, sight.state == Jumping ? 1.5f : 1.f);
    if (distance <= KICK_REACH && busy > kickLands && sight.state != Jumping)
      Fit(Option::Kick, sight.state == Crouching ? 1.5f : 1.f);
    if (distance > PUNCH_REACH && distance <= PUNCH_REACH + LUNGE_GAIN && busy > lunge + punchLands)
      Fit(Option::Lunge, 1.f);
    if (distance > KICK_REACH)
      Fit(Option::Approach, .3f);
    break;
  }
  default: {
    // Keeping its distance: closer when far, back a little when standing in the other's punch, and
    // a blow now and then, a kick the likelier the more the other has been crouching.
    const auto crouches = Share(row, Habit::Crouch);
    if (distance > CLOSE_ENOUGH)
      Fit(Option::Approach, 2.f);
    else if (distance > KICK_REACH)
      Fit(Option::Approach, .6f);
    Fit(Option::Wait, 1.f);
    if (free && distance <= PUNCH_REACH)
      Fit(Option::Retreat, .4f);
    if (free && distance <= PUNCH_REACH)
      Fit(Option::Punch, .35f * (1.f - crouches));
    if (free && distance <= KICK_REACH)
      Fit(Option::Kick, .25f + .6f * crouches);
    if (distance <= KICK_REACH)
      Fit(Option::Guard, .25f);
    break;
  }
  }
  const auto &weights = brain.weights[Index(situation)];
  for (auto option = 0; option < OPTIONS; ++option)
    fit[Index(option)] *= weights[Index(option)];
  const auto total = std::accumulate(fit.begin(), fit.end(), .0f);
  auto chosen = Option::Wait;
  if (total > .0f) {
    // Drawn from the tick and the player, so a fixed loop cannot read it and a test still plays the
    // same match every time.
    Random random(static_cast<uint64_t>(tick), static_cast<uint64_t>(player) * 2u + 1u);
    auto pick = random.Float() * total;
    for (auto option = 0; option < OPTIONS; ++option) {
      pick -= fit[Index(option)];
      if (fit[Index(option)] > .0f && pick <= .0f) {
        chosen = static_cast<Option>(option);
        break;
      }
    }
  }
  brain.option = chosen;
  brain.situation = situation;
  brain.since = tick;
  // An escape is held until the blow has passed, a blow and a jump only for their press.
  const auto hold = situation == Situation::Threat ? std::max(HOLD_TICKS, blowTicks + 2) : chosen == Option::Lunge ? 3
                                                                                                                   : HOLD_TICKS;
  brain.until = tick + hold;
  if (chosen != Option::Wait && chosen != Option::Approach) {
    brain.credited = chosen;
    brain.creditedIn = situation;
    brain.creditedAt = tick;
  }
}
auto DuelSim::Reward(const int player, const float value) -> void {
  auto &brain = brains[player];
  if (tick - brain.creditedAt > CREDIT_TICKS)
    return;
  auto &weight = brain.weights[Index(brain.creditedIn)][Index(brain.credited)];
  weight = std::clamp(weight + LEARNING_RATE * value, LOWEST_WEIGHT, HIGHEST_WEIGHT);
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
  // After the tick, for the next: what each sees and decides from here on.
  Plan(0);
  Plan(1);
}
auto DuelSim::Step(const int player) -> void {
  auto &fighter = fighters[player];
  fighter.previous = fighter.position;
  const auto &animator = animators[player];
  // Each walk carries its own travel, forwards or back, as a blow and a stagger do.
  fighter.position += fighter.facing * animator.rootDelta.z;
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
  // What it came to, for each side's last choice: a blow landed or turned aside, or one taken or
  // wasted.
  Reward(player, landed ? LANDED : WASTED);
  if (inReach)
    Reward(1 - player, landed ? TAKEN : DEFENDED);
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
    const auto &brain = brains[player];
    // Field by field, so no padding the compiler may leave between them reaches a checksum.
    for (const auto &sight : brain.seen) {
      writer.Write(sight.state);
      writer.Write(sight.stateTicks);
      writer.Write(sight.position);
    }
    writer.Write(brain.habits);
    writer.Write(brain.weights);
    writer.Write(brain.lastHabit);
    writer.Write(brain.option);
    writer.Write(brain.situation);
    writer.Write(brain.since);
    writer.Write(brain.until);
    writer.Write(brain.credited);
    writer.Write(brain.creditedIn);
    writer.Write(brain.creditedAt);
  }
  // A part of the rules, which a rollback puts back and two machines compare as they do the rest.
  writer.Write(static_cast<int32_t>(reaction));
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
    auto &brain = brains[player];
    for (auto &sight : brain.seen) {
      sight.state = reader.Read<int32_t>();
      sight.stateTicks = reader.Read<int32_t>();
      sight.position = reader.Read<float>();
    }
    brain.habits = reader.Read<decltype(brain.habits)>();
    brain.weights = reader.Read<decltype(brain.weights)>();
    brain.lastHabit = reader.Read<Habit>();
    brain.option = reader.Read<Option>();
    brain.situation = reader.Read<Situation>();
    brain.since = reader.Read<int64_t>();
    brain.until = reader.Read<int64_t>();
    brain.credited = reader.Read<Option>();
    brain.creditedIn = reader.Read<Situation>();
    brain.creditedAt = reader.Read<int64_t>();
  }
  reaction = reader.Read<int32_t>();
  if (!reader.Ok())
    spdlog::error("[Duel] A snapshot ran out before the state did");
}
} // namespace duel
