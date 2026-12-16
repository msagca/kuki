#pragma once
#include <array>
#include <command_line.hpp>
#include <cstddef>
#include <cstdint>
#include <duel_sim.hpp>
#include <duel_world.hpp>
#include <filesystem>
#include <gesture.hpp>
#include <glm/ext/vector_float3.hpp>
#include <id.hpp>
#include <input_manager.hpp>
#include <match_record.hpp>
#include <memory>
#include <optional>
#include <random.hpp>
#include <roster.hpp>
#include <string>
#include <system.hpp>
#include <vector>
namespace kuki {
class Application;
struct Animator;
} // namespace kuki
namespace duel {
/// @brief The scene's half of the game: the two figures, the camera on them and what a blow does to
/// the picture.
///
/// The game opens in a match, between two fighters drawn at random. The Left and Right arrows change
/// the player's where they stand, and so does the settings' game page, which also starts the match
/// over against another. Only the two a match opens with are loaded before its first frame; the rest
/// are read by a worker while it is played.
///
/// It feeds the rules the buttons and draws what they decide. The rules are in
/// `DuelSim`, which knows nothing of the scene. That is deliberate and it is what makes the
/// game something two machines can play: the rules can be taken back to an earlier tick and run
/// again, and a scene cannot. So the scene is only ever a picture of the rules. Each tick this hands
/// them the buttons and copies the answer into the scene's animators; each frame it puts the figures
/// where the rules have them, between the last two ticks.
///
/// The animators in the scene are therefore not what decides anything. They are stepped by
/// `AnimationSystem` as they always were, and then set to what the rules say, which is the same
/// except on the tick the rules disagree -- a blow landing, or a tick being corrected.
///
/// It was a script on an entity of its own, and is a system because nothing about it is one
/// entity's: it is the whole match. The figures are found each time by the `Seat` they were made
/// with, through `DuelWorld::ForEach`, which the compiler narrows to the one archetype that has one.
class DuelSystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). The fight's tick and placing the figures are about a hundredth of a millisecond; the rest is for the frame that swaps a fighter or takes in one the worker has read, up to .8.
  static constexpr float CPU_SHARE = 1.f;
  /// @brief Leaves the figures as their clips pose them. See `PlaceFigures`.
  static constexpr kuki::Flag NO_IK_FLAG{"--no-ik", kuki::FlagKind::Switch, "", "leave the figures as their clips pose them, without turning their heads to each other"};
  /// @brief Keeps blows from flashing the whole screen. See `ShowImpact`.
  static constexpr kuki::Flag NO_FLASH_FLAG{"--no-flash", kuki::FlagKind::Switch, "", "show blows without the impact frames and flashes, for anyone the flashing troubles"};
  /// @brief Opens on the same two fighters every time, for captures that are to be compared.
  static constexpr kuki::Flag SEED_FLAG{"--seed", kuki::FlagKind::Value, "<number>", "the seed the fighters are drawn from; the same seed draws the same two"};
  /// @brief Saves each match as its `MatchRecord`, the second and later with -2, -3 ... before the
  /// extension, as it ends: at a new match or when the game closes.
  static constexpr kuki::Flag SAVE_REPLAY_FLAG{"--save-replay", kuki::FlagKind::Value, "<file>", "save each match as its fighters, its stage and the buttons each side pressed, as it ends"};
  /// @brief Plays a saved match again in place of both players, on its fighters and stage, after
  /// which both stand still. With `--record` and `--record-frames` its length, a video of it.
  static constexpr kuki::Flag REPLAY_FLAG{"--replay", kuki::FlagKind::Value, "<file>", "play a match saved with --save-replay again, in place of both players"};
  static constexpr std::array FLAGS{NO_IK_FLAG, NO_FLASH_FLAG, SEED_FLAG, SAVE_REPLAY_FLAG, REPLAY_FLAG};
  /// @brief The bindings that change the player's fighter for the one before or after them in the
  /// roster, Q and E unless rebound, and for a second player on the keyboard 4 and 6 on the keypad.
  /// See `ChangeFighter`.
  static constexpr const char *PREVIOUS_FIGHTER_BINDING = "Duel.PreviousFighter";
  static constexpr const char *NEXT_FIGHTER_BINDING = "Duel.NextFighter";
  /// @brief Keys the two presentation settings are kept under. See `kuki::Preferences`.
  static constexpr const char *PREF_WATCH = "duel.watch";
  static constexpr const char *PREF_FLASH = "duel.flash";
  static constexpr const char *PREF_OPPONENT = "duel.opponent";
  /// @brief How many ticks late the unattended player sees a blow, for each of the game page's
  /// "Opponent" choices: too late to see a punch in time, in time for a guard or a duck, and soon
  /// enough to step back. A punch lands 18 ticks after it starts.
  static constexpr std::array<int, 3> REACTIONS{20, 14, 9};
  static constexpr std::array<const char *, 3> OPPONENTS{"Easy", "Normal", "Hard"};
  explicit DuelSystem(kuki::Application &);
  /// @brief Whether a blow, or the stage's lightning, may whiten or invert the whole screen.
  auto IsFlashing() const -> bool {
    return flashing;
  }
  /// @brief Reads the match `--replay` names, before `StageSystem` settles the stage it opens on.
  auto Start() -> void override;
  /// @brief Registers the buttons and the keys, makes the effects, lists its settings, draws the two
  /// fighters and starts their match.
  auto PostStart() -> void override;
  /// @brief The match being played again, or null.
  auto GetPlayback() const -> const MatchRecord *;
  auto Tick() -> void override;
  auto Update(const float) -> void override;
  auto Shutdown() -> void override;
private:
  /// Which fighter each player plays, by place in the roster: the ones in the scene, and the ones
  /// asked for, by the arrows or the settings menu. `Update` puts the second in place of the first at
  /// the top of a frame, rather than between the systems' updates and the drawing of one, and once
  /// both are loaded.
  std::array<size_t, DuelSim::PLAYERS> picks{0, 1};
  std::array<size_t, DuelSim::PLAYERS> wanted{0, 1};
  /// Which of the roster are loaded and dressed, and so can be put in the scene.
  std::array<bool, ROSTER.size()> dressed{};
  /// Which are on the GPU too, and so can take another's place from one frame to the next.
  std::array<bool, ROSTER.size()> ready{};
  std::array<bool, ROSTER.size()> dressing{};
  /// Asked for by the settings menu: the match started over, and not only a fighter changed.
  bool matchPending{};
  /// Shared and not unique because the network system holds the rules too, for as long as the match.
  std::shared_ptr<DuelSim> sim;
  kuki::EntityID sparks{};
  /// A ring thrown out from where a blow lands, and the dust a lunge or a knock kicks up.
  kuki::EntityID shockwave{};
  kuki::EntityID dust{};
  /// The last blow to land, for as long as the picture is still showing it: how long ago, how hard
  /// -- a kick harder than a punch -- and where. Below nought when none is.
  float hitAge{-1.f};
  float hitStrength{};
  glm::vec3 hitPoint{};
  /// Each figure's state as last drawn, to see a lunge or a knock begin.
  std::array<int, DuelSim::PLAYERS> shownState{};
  /// Where the camera is looking and how far back it stands, eased towards where the screen wants it.
  glm::vec3 cameraFocus{.0f, 1.f, .0f};
  float cameraDistance{6.5f};
  bool cameraPlaced{};
  float clock{};
  /// Whether the figures turn their heads to each other, and whether a blow may invert or whiten the
  /// whole screen. Both are settings, kept between runs; `--no-ik` and `--no-flash` turn them off
  /// for one run whatever was saved.
  size_t opponent{1};
  bool watching{true};
  bool flashing{true};
  /// The health each bar shows, and the pale trail that follows it down, as a share of a bar.
  std::array<float, DuelSim::PLAYERS> shownHealth{1.f, 1.f};
  std::array<float, DuelSim::PLAYERS> trailHealth{1.f, 1.f};
  /// A small generator of its own for drawing the fighters, which is presentation and must not
  /// touch anything the rules draw on. Seeded in `PostStart`.
  kuki::Random random;
  int frames{};
  /// The match under way as it is played, where `--save-replay` asks for it, and where it goes.
  std::shared_ptr<MatchRecord> record;
  std::filesystem::path savePath;
  int matches{};
  /// The match `--replay` plays again, and whether its end has been reached and said.
  std::optional<MatchRecord> playback;
  bool playbackOver{};
  /// @brief Writes the match under way, if it is being saved and has a tick in it.
  auto SaveMatch() -> void;
  /// @brief Makes a fighter that has loaded ready for the scene: drawn as a cel, and with the copy
  /// the second player is dressed in when both play the same one.
  auto DressFighter(const size_t) -> void;
  /// @brief Dresses the next fighter the worker has read, one a frame.
  auto TakeInFighters() -> void;
  /// @brief Anyone in the roster but the one given.
  auto DrawOpponent(const size_t) -> size_t;
  /// @brief The seat the player at this machine is in: the first, unless they joined another's match.
  auto LocalPlayer() const -> int;
  /// @brief Places a fighter of the roster for a player.
  auto Spawn(const int seat, const size_t character, const bool alternate = false) -> kuki::EntityID;
  /// @brief Puts the two figures `picks` names in the scene, in place of any that were, each as the
  /// one it replaces stood.
  auto PlaceFigures() -> void;
  /// @brief Gives a figure another's animator and the pose it was last drawn in.
  auto CarryPose(const kuki::EntityID from, const kuki::EntityID to) -> void;
  /// @brief Starts a match between the two in `picks` and hands the rules to the network system.
  auto StartFight() -> void;
  /// @brief Asks for a player's fighter to be the one a step along the roster, wrapping at its ends.
  auto ChangeFighter(const int step, const int player) -> void;
  /// @brief Puts the fighters asked for in the scene, once they are loaded.
  auto ApplyWanted() -> void;
  /// @brief Calls `func(player, id, animator, transform)` for each figure in the scene.
  auto ForEachFigure(auto &&) -> void;
  auto GetAnimator(const int) -> kuki::Animator *;
  /// @brief The entity standing for one of a figure's bones, by the bone's name.
  auto FindBone(const int, const std::string &) -> kuki::EntityID;
  /// @brief Puts the scene's animators in the state the rules have them in.
  auto SyncAnimators() -> void;
  /// @brief Compares the rules' idea of how the root's travel becomes distance with the engine's.
  ///
  /// The rules work it out from the model so that they need no scene; the animation system works it
  /// out from the scene's transforms. They are meant to come to the same thing, and if an asset is
  /// ever exported in a way that makes them differ, the figures would walk at the wrong speed with
  /// nothing to say why.
  auto CheckRootSpace() -> void;
  /// @brief Eases the camera to look at a point from a distance, shaken for a moment by a blow.
  auto AimCamera(const glm::vec3 &, const float, const float) -> void;
  /// @brief Follows the fight: centred between the figures, further back the further apart they are.
  auto MoveCamera(const float) -> void;
  /// @brief What a blow does to the whole picture for the moments after it lands.
  auto ShowImpact(const float) -> void;
  /// @brief The health bars along the top, the one thing drawn over the fight.
  auto DrawHud() -> void;
  /// @brief Gives each figure the goal that turns its head to the other's, or takes it away, as
  /// `watching` says. So the setting takes in the middle of a match and not only at the next.
  auto ApplyWatching() -> void;
  /// @brief Lists the game's settings: the player's fighter, a new match, and the two about how it is
  /// shown.
  auto AddSettings() -> void;
};
} // namespace duel
