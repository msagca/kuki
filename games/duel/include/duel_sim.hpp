#pragma once
#include <animator.hpp>
#include <animator_controller.hpp>
#include <array>
#include <cstdint>
#include <glm/ext/matrix_float3x3.hpp>
#include <gesture.hpp>
#include <rollback.hpp>
#include <span>
#include <string_view>
#include <vector>
namespace kuki {
struct ModelAsset;
} // namespace kuki
namespace duel {
/// A number for this game and its version, given to the network system. Two machines that give
/// different ones are not let play each other, so change it whenever a change to the rules would make
/// an old build and a new one play different games.
inline constexpr uint32_t PROTOCOL = 4;
/// The bit each button has in the mask, in the order the game registers them.
enum Button : int { Left,
  Right,
  Punch,
  Kick,
  Guard,
  Jump,
  Crouch };
/// The states a figure can be in, which is also their order in `DuelStates`.
enum State : int { Idle,
  Walk,
  Back,
  Lunge,
  Punching,
  Kicking,
  Hit,
  Guarding,
  Blocking,
  Jumping,
  Crouching };
/// @brief Where a figure stands, as far as the rules are concerned.
///
/// Along the floor, which is the X axis; nothing in the game moves on any other. A jump goes up and
/// comes down in its clip, which lifts the hips, and the rules know when it is off the floor by how
/// far into the clip it is, as they know when a punch is out (`Avoids`). The scene's copy of
/// this is what is drawn, somewhere between `previous` and `position` depending on how far the frame
/// is between two ticks, and a rule that read it would be reading a picture.
struct Fighter {
  float position{};
  float previous{};
  /// +1 facing up the axis, -1 facing down it.
  float facing{1.f};
  int hits{};
};
/// @brief What one figure saw of the other at the end of a tick: its state, how far into it, and
/// where it stood.
struct Sight {
  int32_t state{Idle};
  int32_t stateTicks{};
  float position{};
};
/// @brief What the unattended player may do next, each held for a few ticks once chosen.
enum class Option : int32_t {
  Guard,
  Retreat,
  Duck,
  Jump,
  Punch,
  Kick,
  Lunge,
  Approach,
  Wait,
  Count
};
/// @brief What the unattended player takes the moment to be, which decides what it may choose and
/// which of its weights it learns.
enum class Situation : int32_t {
  /// Nothing coming and nothing to punish: it keeps its distance, and now and then tries a blow.
  Neutral,
  /// A blow seen coming, or one the other's habits say is coming.
  Threat,
  /// The other is busy for longer than one of its own blows takes to land.
  Opening,
  Count
};
/// @brief What a figure is doing, as the other's habit model counts it.
enum class Habit : int32_t {
  Still,
  Forward,
  Retreat,
  Punch,
  Kick,
  Guard,
  Jump,
  Crouch,
  Count
};
inline constexpr int OPTIONS = static_cast<int>(Option::Count);
inline constexpr int SITUATIONS = static_cast<int>(Situation::Count);
inline constexpr int HABITS = static_cast<int>(Habit::Count);
/// @brief How near the other stands, as the habit model tells moments apart: within a punch, within
/// a kick and a step, and further.
inline constexpr int DISTANCE_BANDS = 3;
/// @brief How many ticks back a figure remembers what it saw, which bounds the reaction delay.
inline constexpr int SIGHT_MEMORY = 32;
/// @brief What one player has learnt of the other in this match, and what it means to do.
///
/// Plain data with fixed sizes, part of the rules' state and of every snapshot, so a tick run again
/// by a rollback learns and decides exactly as it did the first time. Kept for both figures, as the
/// rules do not know which one a person plays: the one nobody plays reads its own.
struct Brain {
  /// What it saw of the other, a tick each, read a reaction delay late.
  std::array<Sight, SIGHT_MEMORY> seen{};
  /// How often the other was seen doing each thing next, after each thing, at each distance:
  /// counted at every change and faded as it goes, so it follows a change of style.
  std::array<std::array<std::array<float, HABITS>, HABITS>, DISTANCE_BANDS> habits{};
  /// How well each option has gone in each situation against this player, nudged after each outcome.
  std::array<std::array<float, OPTIONS>, SITUATIONS> weights{};
  /// What it last saw the other doing, which is what the habit model counts after.
  Habit lastHabit{Habit::Still};
  /// What it is doing, since when, until when it holds to it, and in what situation it chose it.
  Option option{Option::Wait};
  Situation situation{Situation::Neutral};
  int64_t since{};
  int64_t until{};
  /// The choice an outcome is credited to while it is recent, and when it was made.
  Option credited{Option::Wait};
  Situation creditedIn{Situation::Neutral};
  int64_t creditedAt{-1000};
};
/// @brief A blow that was thrown, for whatever is drawing to show.
///
/// Not part of the game's state and not rolled back: it is a record kept beside it. A tick that is
/// run again and throws the same blow finds its record by the tick and the one who threw it, and
/// updates it, so that a spark already shown for it is not shown twice.
struct Impact {
  int64_t tick{};
  int attacker{};
  bool hit{};
  /// Whether it would have landed but for the other's guard.
  bool blocked{};
  /// Where it landed, along the floor and up from it.
  float x{};
  float height{};
  /// Set by whoever shows it, once they have.
  bool shown{};
};
/// @brief What a player does with nobody at the keyboard: walk at the other, stop now and then, and
/// throw blows on ticks far enough apart for each to finish.
///
/// A function of the player and the tick and nothing else, so it can stand in for a person in a test
/// or a second window and be the same every time. Enough to meet, strike, miss and be struck.
auto ScriptedButtons(const int, const int64_t) -> kuki::ButtonMask;
/// @brief The states a figure moves between, in the order of `State`.
auto DuelStates() -> std::vector<kuki::AnimationState>;
/// @brief The node of a fighter whose travel along the floor is the figure's to take.
inline constexpr std::string_view ROOT_NODE = "Root";
/// @brief `DuelStates` with the root, as one controller: what the rules step and the scene draws.
auto DuelController(const kuki::AssetID = kuki::AssetID::Invalid) -> kuki::AnimatorController;
/// @brief How a root node's travel is turned into distance along the floor.
///
/// A clip moves the root in the space of whatever the root hangs from, which an importer is free to
/// have scaled or stood on end, and `AnimationSystem::Tick` takes it through that parent into the
/// entity's own axes. What that comes to does not depend on the scene: the entity's own turn cancels,
/// leaving its scale and the nodes between it and the root. So it can be worked out from the model
/// alone, which is what lets the rules run with no scene at all.
auto RootSpace(const kuki::ModelAsset &, const std::string_view) -> glm::mat3;
/// @brief The whole of the game: both figures, what each player's hands have been doing, and what
/// counts as a hit.
///
/// Nothing in here knows about a window, the scene or the application. A figure is a position and an
/// `Animator` stepped by `StepAnimator` on its own, with the model as the only thing it is given, so
/// the game can be run in a test, run twice over to compare, or put back to a tick and run on. That
/// is what a rollback does to it, and why it is a `RollbackGame`.
///
/// `Match` is the other half: it asks this what the buttons did and draws the answer.
class DuelSim final : public kuki::RollbackGame {
public:
  static constexpr int PLAYERS = 2;
  /// @brief A game of two figures on a floor, given the model whose clips decide how long moves take.
  ///
  /// The model must outlive the game. `rootSpace` is from `RootSpace`, and the identity does for a
  /// model that is not scaled or turned.
  DuelSim(const kuki::ModelAsset &, const int tickRate, const glm::mat3 &rootSpace = glm::mat3(1.f));
  /// @brief Runs one tick. `buttons` is indexed by player, and each one is a mask of `Button`s as
  /// they are on the keyboard: left is left along the floor whichever way the figure faces.
  auto Advance(const int64_t, const std::span<const kuki::ButtonMask>, const bool) -> void override;
  auto Save(std::vector<std::byte> &) const -> void override;
  auto Load(const std::span<const std::byte>) -> void override;
  /// @brief What a player who is not there presses, as its `Brain` has decided.
  ///
  /// It guards, ducks, jumps or steps back from a blow it sees coming, each only where it would work
  /// in time, and the way that beats the blow: under a punch, over a kick early enough for its feet
  /// to be up. It punishes an opening -- a blow missed or blocked, a stagger, a landing -- only with
  /// a blow that lands before the other is free, kicking one who crouches and punching one who
  /// jumps, and lunges in when the other is just out of reach. Otherwise it keeps its distance and
  /// now and then tries a blow. It sees the other a reaction delay late (`SetReaction`), and holds
  /// a decision for a few ticks, so it plays like a person and not a frame reader.
  ///
  /// Within a match it learns: what the other tends to do next at each distance, which lets it guard
  /// before it sees a blow and kick one who keeps crouching, and how well each of its options goes.
  /// It chooses among them by weight through `Random`, seeded by the tick, so a fixed loop cannot
  /// beat it but the same match plays the same way every time. A function of the state alone, so
  /// that it is the same every time the tick is run.
  auto Think(const int) const -> kuki::ButtonMask;
  /// @brief How many ticks late the unattended player sees what the other does, which is how hard it
  /// is to play against: a punch lands `PUNCH_TICK` ticks after it starts, so below that it can be
  /// seen in time. Clamped to what a `Brain` remembers. Part of the state, set before the first tick
  /// as the rest of the state is: a change in the middle of a match is one the other machine of a
  /// match over a network does not make.
  auto SetReaction(const int) -> void;
  auto GetReaction() const -> int;
  auto GetBrain(const int) const -> const Brain &;
  auto GetTick() const -> int64_t;
  auto GetRootSpace() const -> const glm::mat3 &;
  auto GetFighter(const int) const -> const Fighter &;
  auto GetAnimator(const int) const -> const kuki::Animator &;
  auto GetImpacts() -> std::vector<Impact> &;
  /// @brief Whether a blow is written to the log when it is thrown. On, except on ticks run again.
  auto SetLogging(const bool) -> void;
private:
  const kuki::ModelAsset &model;
  int tickRate;
  glm::mat3 rootSpace;
  std::array<Fighter, PLAYERS> fighters;
  /// The states both figures move between. Their own, not the scene's: the rules run without one.
  kuki::AnimatorController controller;
  std::array<kuki::Animator, PLAYERS> animators;
  /// One for each player, local or not: they keep nothing but the masks, so each is a function of
  /// what its player pressed.
  std::array<kuki::GestureRecognizer, PLAYERS> gestures;
  std::vector<Impact> impacts;
  std::array<Brain, PLAYERS> brains{};
  /// How long each state's clip lasts in ticks, from the model, for telling how long the other is
  /// busy for; and how far a step back carries a figure in a tick.
  std::array<int, Crouching + 1> stateTicks{};
  float retreatSpeed{};
  int reaction{14};
  kuki::GestureID punch{kuki::INVALID_GESTURE};
  kuki::GestureID kick{kuki::INVALID_GESTURE};
  kuki::GestureID lunge{kuki::INVALID_GESTURE};
  kuki::GestureID jump{kuki::INVALID_GESTURE};
  int64_t tick{};
  bool replaying{};
  bool logging{true};
  /// @brief Moves a figure by what its animation travelled this tick and resolves what it started.
  auto Step(const int) -> void;
  auto Strike(const int, const float, const float) -> void;
  /// @brief Whether a blow landing this high off the floor would pass the figure by: over a crouch,
  /// or under a jump while its feet are up.
  auto Avoids(const kuki::Animator &, const float height) const -> bool;
  /// @brief Whether a figure is doing nothing it has to finish, and so may start something. Standing
  /// on guard is one of those: the guard comes down for whatever is asked for next.
  auto IsFree(const kuki::Animator &) const -> bool;
  /// @brief What a player sees and learns this tick, and what it decides to do from the next.
  auto Plan(const int) -> void;
  /// @brief Credits the outcome of a blow to a player's recent choice, better or worse.
  auto Reward(const int, const float) -> void;
};
} // namespace duel
