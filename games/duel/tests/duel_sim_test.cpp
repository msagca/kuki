#include <algorithm>
#include <array>
#include <duel_sim.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>
#include <map>
#include <model_asset.hpp>
#include <rollback.hpp>
#include <simulated_link.hpp>
using namespace kuki;
using namespace duel;
namespace {
constexpr int RATE = 60;
auto Clip(std::string name, const float seconds) -> AnimationClip {
  AnimationClip clip;
  clip.name = std::move(name);
  clip.duration = seconds * 30.f;
  clip.ticksPerSecond = 30.f;
  return clip;
}
/// @brief A fighter with the clips the game asks for, a walk that carries the root two units along
/// Z in a second, which is a thirtieth of a unit a tick, a walk back at seven tenths of that, and a
/// block that pushes it back.
auto MakeModel() -> ModelAsset {
  ModelAsset model{AssetID{}};
  model.nodes.resize(2);
  model.nodes[0].name = "Fighter";
  model.nodes[0].transform = glm::mat4(1.f);
  model.nodes[1].name = "Root";
  model.nodes[1].parent = 0;
  model.nodes[1].transform = glm::mat4(1.f);
  auto walk = Clip("Walk", 1.f);
  walk.channels.push_back({.nodeIndex = 1, .nodeName = "Root", .positions = {{.0f, {.0f, .0f, .0f}}, {30.f, {.0f, .0f, 2.f}}}});
  auto back = Clip("WalkBack", 1.f);
  back.channels.push_back({.nodeIndex = 1, .nodeName = "Root", .positions = {{.0f, {.0f, .0f, .0f}}, {30.f, {.0f, .0f, -1.4f}}}});
  auto block = Clip("Block", 6.f / 30.f);
  block.channels.push_back({.nodeIndex = 1, .nodeName = "Root", .positions = {{.0f, {.0f, .0f, .0f}}, {6.f, {.0f, .0f, -.14f}}}});
  model.animations = {Clip("Idle", 1.f), walk, back, Clip("Punch", 1.f), Clip("Kick", 1.f), Clip("Hit", .5f), Clip("Guard", 2.f), block, Clip("Jump", 28.f / 30.f), Clip("Crouch", 2.f)};
  return model;
}
/// @brief `MakeModel` with the blows and the stagger as long as `tools/make_fighter.py` makes them,
/// for what depends on how many ticks each side has to spare.
auto MakeTimedModel() -> ModelAsset {
  auto model = MakeModel();
  for (auto &clip : model.animations)
    if (clip.name == "Punch")
      clip.duration = 24.f;
    else if (clip.name == "Kick")
      clip.duration = 30.f;
    else if (clip.name == "Hit")
      clip.duration = 20.f;
  return model;
}
constexpr ButtonMask LEFT = 1u << Button::Left;
constexpr ButtonMask RIGHT = 1u << Button::Right;
constexpr ButtonMask PUNCH = 1u << Button::Punch;
constexpr ButtonMask KICK = 1u << Button::Kick;
constexpr ButtonMask GUARD = 1u << Button::Guard;
constexpr ButtonMask JUMP = 1u << Button::Jump;
constexpr ButtonMask CROUCH = 1u << Button::Crouch;
auto Distance(const DuelSim &sim) -> float {
  return sim.GetFighter(1).position - sim.GetFighter(0).position;
}
auto Step(DuelSim &sim, const ButtonMask first, const ButtonMask second, const int ticks = 1) -> void {
  const std::array<ButtonMask, 2> masks{first, second};
  for (auto tick = 0; tick < ticks; ++tick)
    sim.Advance(sim.GetTick(), masks, false);
}
/// @brief Walks both figures in until each is within reach of the other's punch, and stops them: a
/// walk's last stride is taken on the tick after its button comes up.
auto Close(DuelSim &sim) -> void {
  for (auto tick = 0; tick < 600 && Distance(sim) > 1.1f; ++tick)
    Step(sim, RIGHT, LEFT);
  Step(sim, 0, 0, 2);
  ASSERT_LE(Distance(sim), 1.1f);
  ASSERT_EQ(sim.GetAnimator(0).state, Idle);
}
/// @brief The first figure throws a blow at the second's guard and then guards; the second answers
/// with punches the moment the block lets it, a press every other tick as a player hammering the
/// button would. Answers how many of those punches landed.
auto AnswerABlockedBlow(const ModelAsset &model, const ButtonMask blow) -> int {
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  Close(sim);
  Step(sim, blow, GUARD);
  auto blocked = false;
  for (auto tick = 0; tick < 200; ++tick) {
    blocked |= sim.GetAnimator(1).state == Blocking;
    Step(sim, GUARD, blocked ? (tick % 2 == 0 ? PUNCH : 0u) : GUARD);
  }
  EXPECT_TRUE(blocked) << "the blow was never blocked, so there was nothing to answer";
  EXPECT_EQ(sim.GetFighter(0).hits, 0);
  return sim.GetFighter(1).hits;
}
/// @brief The first figure throws a blow at the second, which jumps `lead` ticks before the blow is
/// thrown (or after it, if `lead` is negative). Answers how many landed.
auto BlowAtAJump(const ModelAsset &model, const ButtonMask blow, const int lead) -> int {
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  Close(sim);
  for (auto tick = -std::max(lead, 0); tick < 120; ++tick)
    Step(sim, tick == 0 ? blow : 0u, tick == -lead ? JUMP : 0u);
  EXPECT_EQ(sim.GetImpacts().size(), 1u);
  return sim.GetFighter(0).hits;
}
auto Snapshot(const DuelSim &sim) -> std::vector<std::byte> {
  std::vector<std::byte> bytes;
  sim.Save(bytes);
  return bytes;
}
/// The game as it would have gone with no link at all, with a digest of its state after each tick.
class Traced final : public RollbackGame {
public:
  explicit Traced(const ModelAsset &model)
    : sim(model, RATE) {
    sim.SetLogging(false);
  }
  DuelSim sim;
  std::map<int64_t, uint32_t> trace;
  auto Advance(const int64_t tick, const std::span<const ButtonMask> buttons, const bool replay) -> void override {
    sim.Advance(tick, buttons, replay);
    uint32_t hash = 2166136261u;
    for (const auto byte : Snapshot(sim))
      hash = (hash ^ static_cast<uint32_t>(byte)) * 16777619u;
    trace[tick] = hash;
  }
  auto Save(std::vector<std::byte> &out) const -> void override {
    sim.Save(out);
  }
  auto Load(const std::span<const std::byte> in) -> void override {
    sim.Load(in);
  }
};
} // namespace
TEST(DuelSim, StartsWithTheFiguresFacingEachOther) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  EXPECT_LT(sim.GetFighter(0).position, sim.GetFighter(1).position);
  EXPECT_EQ(sim.GetFighter(0).facing, 1.f);
  EXPECT_EQ(sim.GetFighter(1).facing, -1.f);
  EXPECT_EQ(sim.GetAnimator(0).state, Idle);
}
TEST(DuelSim, WalksTowardsTheOtherWhateverWayItFaces) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  const auto before = Distance(sim);
  // The keyboard is the same for both, so the second walks forwards by pressing the other key.
  Step(sim, RIGHT, LEFT, 30);
  EXPECT_LT(Distance(sim), before - .5f);
  EXPECT_EQ(sim.GetAnimator(0).state, Walk);
  EXPECT_EQ(sim.GetAnimator(1).state, Walk);
}
TEST(DuelSim, StepsBackFromTheOtherByTheOtherKey) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  const auto before = Distance(sim);
  Step(sim, LEFT, RIGHT, 30);
  EXPECT_GT(Distance(sim), before + .3f);
  EXPECT_EQ(sim.GetAnimator(0).state, Back);
  EXPECT_EQ(sim.GetAnimator(1).state, Back);
}
TEST(DuelSim, ALandedBlowCountsAndStaggersTheOther) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  for (auto tick = 0; tick < 600 && Distance(sim) > 1.1f; ++tick)
    Step(sim, RIGHT, 0);
  ASSERT_LE(Distance(sim), 1.1f);
  Step(sim, RIGHT | PUNCH, 0);
  Step(sim, 0, 0, 40);
  EXPECT_EQ(sim.GetFighter(0).hits, 1);
  EXPECT_EQ(sim.GetFighter(1).hits, 0);
  ASSERT_EQ(sim.GetImpacts().size(), 1u);
  EXPECT_TRUE(sim.GetImpacts()[0].hit);
  EXPECT_EQ(sim.GetImpacts()[0].attacker, 0);
}
TEST(DuelSim, ABlowOutOfReachMissesAndIsStillRecorded) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  Step(sim, PUNCH, 0);
  Step(sim, 0, 0, 40);
  EXPECT_EQ(sim.GetFighter(0).hits, 0);
  ASSERT_EQ(sim.GetImpacts().size(), 1u);
  EXPECT_FALSE(sim.GetImpacts()[0].hit);
}
TEST(DuelSim, AGuardedBlowDoesNotLandAndPushesTheDefenderBack) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  ASSERT_NO_FATAL_FAILURE(Close(sim));
  const auto before = Distance(sim);
  Step(sim, PUNCH, GUARD);
  auto blocking = false;
  for (auto tick = 0; tick < 40; ++tick) {
    Step(sim, 0, GUARD);
    blocking |= sim.GetAnimator(1).state == Blocking;
  }
  EXPECT_TRUE(blocking);
  EXPECT_EQ(sim.GetFighter(0).hits, 0);
  ASSERT_EQ(sim.GetImpacts().size(), 1u);
  EXPECT_FALSE(sim.GetImpacts()[0].hit);
  EXPECT_TRUE(sim.GetImpacts()[0].blocked);
  EXPECT_GT(Distance(sim), before + .1f);
  // The block hands back to the guard while the button is still held, and lets go when it is not.
  EXPECT_EQ(sim.GetAnimator(1).state, Guarding);
  Step(sim, 0, 0);
  EXPECT_EQ(sim.GetAnimator(1).state, Idle);
}
TEST(DuelSim, AFigureOnGuardStandsItsGround) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  const auto before = Distance(sim);
  Step(sim, RIGHT | GUARD, LEFT | GUARD, 30);
  EXPECT_EQ(sim.GetAnimator(0).state, Guarding);
  EXPECT_EQ(sim.GetAnimator(1).state, Guarding);
  EXPECT_EQ(Distance(sim), before);
}
TEST(DuelSim, ABlowIsThrownFromBehindTheGuardAndTheGuardGoesBackUp) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  Step(sim, GUARD, 0, 5);
  Step(sim, GUARD | PUNCH, 0);
  EXPECT_EQ(sim.GetAnimator(0).state, Punching);
  Step(sim, GUARD, 0, 80);
  EXPECT_EQ(sim.GetAnimator(0).state, Guarding);
}
TEST(DuelSim, AKickOnGuardCanBePunishedAndAPunchCannot) {
  const auto model = MakeTimedModel();
  EXPECT_EQ(AnswerABlockedBlow(model, PUNCH), 0);
  EXPECT_EQ(AnswerABlockedBlow(model, KICK), 1);
}
TEST(DuelSim, ACrouchDucksAPunchAndNotAKick) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  ASSERT_NO_FATAL_FAILURE(Close(sim));
  Step(sim, PUNCH, CROUCH);
  Step(sim, 0, CROUCH, 60);
  EXPECT_EQ(sim.GetAnimator(1).state, Crouching);
  EXPECT_EQ(sim.GetFighter(0).hits, 0);
  ASSERT_EQ(sim.GetImpacts().size(), 1u);
  EXPECT_FALSE(sim.GetImpacts()[0].hit);
  EXPECT_FALSE(sim.GetImpacts()[0].blocked);
  Step(sim, KICK, CROUCH);
  Step(sim, 0, CROUCH, 60);
  EXPECT_EQ(sim.GetFighter(0).hits, 1);
}
TEST(DuelSim, ACrouchStandsItsGroundWinsOverTheGuardAndThrowsStanding) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  const auto before = Distance(sim);
  Step(sim, RIGHT | CROUCH | GUARD, LEFT | CROUCH, 30);
  EXPECT_EQ(sim.GetAnimator(0).state, Crouching);
  EXPECT_EQ(sim.GetAnimator(1).state, Crouching);
  EXPECT_EQ(Distance(sim), before);
  // A blow asked for from a crouch is thrown, and the figure goes back down after it while the
  // button is held, as it does behind a guard.
  Step(sim, CROUCH | PUNCH, 0);
  EXPECT_EQ(sim.GetAnimator(0).state, Punching);
  Step(sim, CROUCH, 0, 80);
  EXPECT_EQ(sim.GetAnimator(0).state, Crouching);
  Step(sim, 0, 0);
  EXPECT_EQ(sim.GetAnimator(0).state, Idle);
}
TEST(DuelSim, AJumpGoesStraightUpAndComesDownWhereItLeft) {
  const auto model = MakeTimedModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  const auto before = sim.GetFighter(0).position;
  // Held, it is one jump and not one after another: it is a press, as a blow is.
  Step(sim, JUMP, 0);
  EXPECT_EQ(sim.GetAnimator(0).state, Jumping);
  Step(sim, JUMP, 0, 40);
  EXPECT_EQ(sim.GetAnimator(0).state, Jumping) << "a jump is seen through once it leaves";
  Step(sim, JUMP, 0, 40);
  EXPECT_EQ(sim.GetAnimator(0).state, Idle);
  EXPECT_EQ(sim.GetFighter(0).position, before);
}
TEST(DuelSim, AJumpClearsAKickAndNotAPunch) {
  const auto model = MakeTimedModel();
  // Jumping as the blow is thrown carries the feet over a kick at the waist and into a punch at the
  // chin.
  EXPECT_EQ(BlowAtAJump(model, KICK, 0), 0);
  EXPECT_EQ(BlowAtAJump(model, PUNCH, 0), 1);
  EXPECT_EQ(BlowAtAJump(model, PUNCH, 6), 1);
  // A jump read early enough to come down before the kick does, or too late to be up when it lands,
  // is kicked.
  EXPECT_EQ(BlowAtAJump(model, KICK, 30), 1);
  EXPECT_EQ(BlowAtAJump(model, KICK, -10), 1);
  EXPECT_EQ(BlowAtAJump(model, KICK, 6), 0);
}
TEST(DuelSim, ALungeIsTwoTapsForwardsForEitherFigure) {
  const auto model = MakeModel();
  for (const auto player : {0, 1}) {
    DuelSim sim(model, RATE);
    sim.SetLogging(false);
    const auto forward = player == 0 ? RIGHT : LEFT;
    const auto back = player == 0 ? LEFT : RIGHT;
    std::array<ButtonMask, 2> masks{};
    for (const auto pressed : {forward, 0u, forward}) {
      masks[player] = pressed;
      sim.Advance(sim.GetTick(), masks, false);
    }
    EXPECT_EQ(sim.GetAnimator(player).state, Lunge) << "player " << player;
    EXPECT_NE(sim.GetAnimator(1 - player).state, Lunge) << "player " << player;
    // Two taps of the other key are two steps back and not a lunge.
    DuelSim other(model, RATE);
    other.SetLogging(false);
    masks = {};
    for (const auto pressed : {back, 0u, back}) {
      masks[player] = pressed;
      other.Advance(other.GetTick(), masks, false);
    }
    EXPECT_NE(other.GetAnimator(player).state, Lunge) << "player " << player;
  }
}
/// @brief A blow begun in a match, and what the figure it was aimed at was doing as it began.
struct Begun {
  int attacker{};
  int blow{};
  int target{};
  bool landed{};
};
/// @brief Plays a match with the second figure left to `Think` and the first to `first`, and returns
/// every blow either began, with whether it landed.
template <typename F>
auto Blows(DuelSim &sim, const int ticks, F first) -> std::vector<Begun> {
  std::vector<Begun> blows;
  std::array<int, 2> open{-1, -1};
  for (auto tick = 0; tick < ticks; ++tick) {
    const auto now = sim.GetTick();
    const std::array<ButtonMask, 2> masks{first(sim, now), sim.Think(1)};
    const std::array before{sim.GetAnimator(0).state, sim.GetAnimator(1).state};
    sim.Advance(now, masks, false);
    for (auto player = 0; player < 2; ++player) {
      const auto state = sim.GetAnimator(player).state;
      if ((state == Punching || state == Kicking) && state != before[player]) {
        open[player] = static_cast<int>(blows.size());
        blows.push_back({player, state, before[1 - player]});
      }
    }
    for (const auto &impact : sim.GetImpacts())
      if (impact.tick == now && open[impact.attacker] >= 0)
        blows[static_cast<size_t>(open[impact.attacker])].landed = impact.hit;
  }
  return blows;
}
/// @brief Walks the first figure in to within a punch of the second, and stops.
auto WalkIn(const DuelSim &sim) -> ButtonMask {
  return Distance(sim) > 1.1f ? RIGHT : 0u;
}
TEST(DuelSim, TheUnattendedPlayerMeetsThePlayerAndLandsBlows) {
  const auto model = MakeTimedModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  // The player walks a little way and waits; the other closes the rest and strikes.
  Blows(sim, 1200, [](const DuelSim &, const int64_t tick) { return tick < 60 ? RIGHT : 0u; });
  EXPECT_LT(Distance(sim), 2.f);
  EXPECT_GT(sim.GetFighter(1).hits, 0);
}
/// @brief The first figure walks in and throws one blow on `blowAt`, while the other plays itself;
/// what came of it, whether the other was free to answer when it could first have seen it, and what
/// the other did meanwhile.
struct Answer {
  bool thrown{};
  bool landed{};
  bool free{};
  bool ducked{};
  bool jumped{};
};
auto AnswerTo(const ModelAsset &model, const int reaction, const ButtonMask blow, const int64_t blowAt) -> Answer {
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  sim.SetReaction(reaction);
  Answer answer;
  auto start = int64_t{-1};
  for (int64_t tick = 0; tick < blowAt + 80; ++tick) {
    auto first = tick < blowAt ? WalkIn(sim) : 0u;
    if (tick >= blowAt && start < 0 && (sim.GetAnimator(0).state == Idle || sim.GetAnimator(0).state == Walk)) {
      first = blow;
      start = tick;
    }
    const std::array<ButtonMask, 2> masks{first, sim.Think(1)};
    const auto before = sim.GetAnimator(1).state;
    sim.Advance(tick, masks, false);
    // The other sees the blow `reaction` ticks after it begins, and answers from the tick after.
    if (start >= 0 && tick == start + reaction)
      answer.free = sim.GetAnimator(1).state == Idle || sim.GetAnimator(1).state == Walk || sim.GetAnimator(1).state == Back || sim.GetAnimator(1).state == Guarding;
    answer.ducked |= start >= 0 && sim.GetAnimator(1).state == Crouching;
    // Only a jump begun while the blow is on its way is an answer to it; one later is to a blow the
    // other's habits say comes next.
    answer.jumped |= start >= 0 && tick < start + 24 && sim.GetAnimator(1).state == Jumping && before != Jumping;
    for (const auto &impact : sim.GetImpacts())
      if (impact.tick == tick && impact.attacker == 0 && start >= 0) {
        answer.thrown = std::abs(Distance(sim)) <= 1.5f;
        answer.landed = impact.hit;
      }
  }
  return answer;
}
TEST(DuelSim, TheUnattendedPlayerTurnsAsideAPunchItSeesInTimeAndSometimesDucksIt) {
  const auto model = MakeTimedModel();
  auto ducks = 0;
  auto answered = 0;
  for (int64_t at = 150; at < 210; ++at) {
    const auto answer = AnswerTo(model, 8, PUNCH, at);
    if (!answer.thrown || !answer.free)
      continue;
    ++answered;
    EXPECT_FALSE(answer.landed) << "a punch thrown on tick " << at;
    ducks += answer.ducked ? 1 : 0;
  }
  EXPECT_GT(answered, 10);
  EXPECT_GT(ducks, 0);
}
TEST(DuelSim, TheUnattendedPlayerJumpsAKickOnlyIfItSeesItEarlyEnough) {
  const auto model = MakeTimedModel();
  auto jumps = 0;
  auto answered = 0;
  for (int64_t at = 150; at < 210; ++at) {
    const auto early = AnswerTo(model, 3, KICK, at);
    if (early.thrown && early.free) {
      ++answered;
      EXPECT_FALSE(early.landed) << "a kick thrown on tick " << at;
      jumps += early.jumped ? 1 : 0;
    }
    // Seen ten ticks in, the feet could not be up when it lands, so it does not try.
    const auto late = AnswerTo(model, 10, KICK, at);
    EXPECT_FALSE(late.thrown && late.free && late.jumped) << "a kick thrown on tick " << at;
  }
  EXPECT_GT(answered, 10);
  EXPECT_GT(jumps, 0);
}
TEST(DuelSim, TheUnattendedPlayerCannotAnswerABlowBeforeItsReaction) {
  const auto model = MakeTimedModel();
  for (const auto reaction : {6, 14, 20}) {
    // Two matches the same until one throws a punch: what the other does is the same in both until
    // the punch could have been seen.
    DuelSim quiet(model, RATE);
    DuelSim punched(model, RATE);
    for (auto *sim : {&quiet, &punched}) {
      sim->SetLogging(false);
      sim->SetReaction(reaction);
    }
    constexpr int64_t PUNCH_AT = 200;
    for (int64_t tick = 0; tick <= PUNCH_AT + reaction; ++tick) {
      const auto walk = tick < PUNCH_AT ? WalkIn(quiet) : 0u;
      ASSERT_EQ(quiet.Think(1), punched.Think(1)) << "reaction " << reaction << ", tick " << tick;
      const std::array<ButtonMask, 2> calm{walk, quiet.Think(1)};
      const std::array<ButtonMask, 2> blow{tick == PUNCH_AT ? PUNCH : walk, punched.Think(1)};
      quiet.Advance(tick, calm, false);
      punched.Advance(tick, blow, false);
    }
    ASSERT_EQ(punched.GetAnimator(0).state, Punching);
  }
}
/// @brief The share of the ticks the first figure stood still within a punch of the second that the
/// second spent on guard or crouched, over the second minute of a match against a first figure who
/// walks in and, if `punches`, punches whenever it can.
auto ShareOnGuard(const ModelAsset &model, const bool punches) -> float {
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  // Too slow to see a punch in time, so whatever guard it keeps up it keeps from the habit.
  sim.SetReaction(20);
  auto guarded = 0;
  auto standing = 0;
  for (int64_t tick = 0; tick < 3600 * 2; ++tick) {
    const auto first = Distance(sim) > 1.1f ? RIGHT : (punches && tick % 50 == 0 ? PUNCH : 0u);
    const std::array<ButtonMask, 2> masks{first, sim.Think(1)};
    sim.Advance(tick, masks, false);
    const auto own = sim.GetAnimator(1).state;
    if (tick >= 3600 && sim.GetAnimator(0).state == Idle && Distance(sim) < 1.3f) {
      ++standing;
      guarded += own == Guarding || own == Blocking || own == Crouching ? 1 : 0;
    }
  }
  EXPECT_GT(standing, 300);
  return static_cast<float>(guarded) / static_cast<float>(std::max(1, standing));
}
TEST(DuelSim, TheUnattendedPlayerLearnsToGuardAgainstAPlayerWhoKeepsPunching) {
  const auto model = MakeTimedModel();
  EXPECT_GT(ShareOnGuard(model, true), ShareOnGuard(model, false) + .15f);
}
/// @brief The share of the second figure's blows that are kicks, over three minutes against a first
/// figure who walks in and stands and, if `ducks`, drops into a crouch whenever a blow begins.
auto ShareKicked(const ModelAsset &model, const bool ducks) -> float {
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  int64_t downUntil = 0;
  const auto blows = Blows(sim, 3600 * 3, [&](const DuelSim &rules, const int64_t tick) {
    const auto other = rules.GetAnimator(1).state;
    if (ducks && (other == Punching || other == Kicking) && rules.GetAnimator(1).stateTicks == 0)
      downUntil = tick + 40;
    if (tick < downUntil)
      return CROUCH;
    return Distance(rules) > 1.1f ? RIGHT : 0u;
  });
  auto thrown = 0;
  auto kicked = 0;
  // Only those begun at someone standing: the kick is chosen for the crouch to come, not one seen.
  for (const auto &blow : blows)
    if (blow.attacker == 1 && blow.target != Crouching) {
      ++thrown;
      kicked += blow.blow == Kicking ? 1 : 0;
    }
  EXPECT_GT(thrown, 50);
  return static_cast<float>(kicked) / static_cast<float>(std::max(1, thrown));
}
TEST(DuelSim, TheUnattendedPlayerKicksMoreAgainstAPlayerWhoKeepsDucking) {
  const auto model = MakeTimedModel();
  EXPECT_GT(ShareKicked(model, true), ShareKicked(model, false) + .3f);
}
TEST(DuelSim, TheUnattendedPlayerPlaysTheSameMatchEveryTime) {
  const auto model = MakeTimedModel();
  const auto Play = [&] {
    DuelSim sim(model, RATE);
    sim.SetLogging(false);
    Blows(sim, 2400, [](const DuelSim &, const int64_t tick) { return ScriptedButtons(0, tick); });
    return Snapshot(sim);
  };
  EXPECT_EQ(Play(), Play());
}
TEST(DuelSim, ARoundTripThroughASnapshotIsExact) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  std::vector<std::byte> middle;
  for (int64_t tick = 0; tick < 500; ++tick) {
    if (tick == 200)
      middle = Snapshot(sim);
    Step(sim, ScriptedButtons(0, tick), ScriptedButtons(1, tick));
  }
  const auto end = Snapshot(sim);
  ASSERT_NE(middle, end);
  // Put back to the middle and played on again with the same buttons, it must end in the same place
  // in every byte: anything it forgot to write down would be remembered wrongly here.
  sim.Load(middle);
  EXPECT_EQ(sim.GetTick(), 200);
  for (int64_t tick = 200; tick < 500; ++tick)
    Step(sim, ScriptedButtons(0, tick), ScriptedButtons(1, tick));
  EXPECT_EQ(Snapshot(sim), end);
  EXPECT_GT(sim.GetFighter(0).hits + sim.GetFighter(1).hits, 0) << "the script never landed a blow, so this proved little";
}
TEST(DuelSim, ABlowThrownAgainOnReplayKeepsItsRecord) {
  const auto model = MakeModel();
  DuelSim sim(model, RATE);
  sim.SetLogging(false);
  std::vector<std::byte> start;
  for (int64_t tick = 0; tick < 500; ++tick) {
    if (tick == 100)
      start = Snapshot(sim);
    Step(sim, ScriptedButtons(0, tick), ScriptedButtons(1, tick));
  }
  auto &impacts = sim.GetImpacts();
  ASSERT_FALSE(impacts.empty());
  const auto count = impacts.size();
  for (auto &impact : impacts)
    impact.shown = true;
  sim.Load(start);
  for (int64_t tick = 100; tick < 500; ++tick) {
    const std::array<ButtonMask, 2> masks{ScriptedButtons(0, tick), ScriptedButtons(1, tick)};
    sim.Advance(tick, masks, true);
  }
  EXPECT_EQ(sim.GetImpacts().size(), count);
  for (const auto &impact : sim.GetImpacts())
    if (impact.tick >= 100)
      EXPECT_TRUE(impact.shown) << "tick " << impact.tick;
}
TEST(DuelSim, TwoMachinesPlayingTheSameMatchAgreeUnderBadConditions) {
  const auto model = MakeModel();
  constexpr int64_t TICKS = 1200;
  constexpr int DELAY = 2;
  Traced reference(model);
  for (int64_t tick = 0; tick < TICKS; ++tick) {
    // A button asked for on a tick counts `DELAY` ticks later, and the first ticks have none.
    const std::array<ButtonMask, 2> masks{tick < DELAY ? 0u : ScriptedButtons(0, tick - DELAY), tick < DELAY ? 0u : ScriptedButtons(1, tick - DELAY)};
    reference.Advance(tick, masks, false);
  }
  SimulatedLink link({.latency = 4, .jitter = 3, .loss = .15f, .duplicate = .1f, .seed = 21});
  Traced firstGame(model), secondGame(model);
  RollbackSession first(firstGame, link.First(), {.localPlayer = 0, .inputDelay = DELAY});
  RollbackSession second(secondGame, link.Second(), {.localPlayer = 1, .inputDelay = DELAY});
  for (auto unit = 0; unit < TICKS * 50 && (first.GetTick() < TICKS || second.GetTick() < TICKS); ++unit) {
    if (first.GetTick() < TICKS)
      first.Step(ScriptedButtons(0, first.GetTick()));
    if (second.GetTick() < TICKS)
      second.Step(ScriptedButtons(1, second.GetTick()));
    link.Step();
  }
  ASSERT_EQ(first.GetTick(), TICKS);
  ASSERT_EQ(second.GetTick(), TICKS);
  EXPECT_FALSE(first.IsDesynced());
  EXPECT_FALSE(second.IsDesynced());
  EXPECT_GT(first.GetStats().rollbacks + second.GetStats().rollbacks, 0);
  const auto settled = std::min(first.GetConfirmedTick(), second.GetConfirmedTick());
  EXPECT_GT(settled, TICKS / 2);
  for (int64_t tick = 0; tick <= settled; ++tick) {
    ASSERT_EQ(firstGame.trace.at(tick), reference.trace.at(tick)) << "the first machine's tick " << tick;
    ASSERT_EQ(secondGame.trace.at(tick), reference.trace.at(tick)) << "the second machine's tick " << tick;
  }
  // The comparison says nothing unless the match had something in it to disagree about.
  EXPECT_GT(reference.sim.GetFighter(0).hits + reference.sim.GetFighter(1).hits, 0);
}
TEST(RootSpace, KeepsTheEntitysScaleAndTheNodesBetween) {
  ModelAsset model{AssetID{}};
  model.nodes.resize(3);
  model.nodes[0].name = "Fighter";
  model.nodes[0].parent = -1;
  // A turn and a scale: the turn is the game's to set and is dropped, the scale is kept.
  model.nodes[0].transform = glm::rotate(glm::mat4(1.f), glm::radians(90.f), glm::vec3(0.f, 1.f, 0.f)) * glm::scale(glm::mat4(1.f), glm::vec3(2.f, 3.f, 4.f));
  model.nodes[1].name = "Armature";
  model.nodes[1].parent = 0;
  model.nodes[1].transform = glm::scale(glm::mat4(1.f), glm::vec3(.5f));
  model.nodes[2].name = "Root";
  model.nodes[2].parent = 1;
  model.nodes[2].transform = glm::mat4(1.f);
  const auto space = RootSpace(model, "Root");
  const auto travel = space * glm::vec3(0.f, 0.f, 1.f);
  EXPECT_NEAR(travel.x, 0.f, 1e-5f);
  EXPECT_NEAR(travel.y, 0.f, 1e-5f);
  EXPECT_NEAR(travel.z, 2.f, 1e-5f);
  EXPECT_EQ(RootSpace(model, "Nowhere"), glm::mat3(1.f));
}
