#pragma once
#include <array>
#include <command_line.hpp>
#include <cstdint>
#include <input_manager.hpp>
#include <key.hpp>
#include <random.hpp>
#include <stage.hpp>
#include <system.hpp>
namespace kuki {
class Application;
struct Light;
} // namespace kuki
namespace duel {
/// @brief The place the match is fought in, and everything in it that moves without being told to.
///
/// Builds the stage the command line names, or the first one, once the game has built its scene;
/// builds the next or the one before on the keys in `STAGE_KEYS`; and keeps the stage alive in
/// between -- fires that flicker, a beacon that blinks, a sign that stutters, lightning over the
/// alley.
///
/// Presentation only, like the scene it dresses. Nothing here is read by the rules, so two machines
/// playing each other on different stages are playing the same game.
///
/// Listed after `DuelSystem`, which writes the scene's `ScreenEffects` afresh each frame: a flash
/// of lightning is laid over whatever the fight has already put there, rather than written under it
/// and lost.
class StageSystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). Moving the stage's lights and rain.
  static constexpr float CPU_SHARE = .3f;
  static constexpr kuki::Flag STAGE_FLAG{"--stage", kuki::FlagKind::Value, "<name>", "the stage to fight on: alley, temple, rooftop or shrine"};
  static constexpr std::array FLAGS{STAGE_FLAG};
  /// @brief The name a replay keeps the stage the match opened on under
  /// (`NetworkSystem::SetReplayValue`).
  static constexpr const char *REPLAY_STAGE = "duel.stage";
  explicit StageSystem(kuki::Application &);
  /// @brief Settles the stage the match opens on, here and not where it is built, as `DuelSystem`
  /// begins the first match before then and a replay reads it as a match begins.
  auto Start() -> void override;
  auto PostStart() -> void override;
  auto Update(const float) -> void override;
  auto Shutdown() -> void override;
private:
  /// @brief A binding that moves the fight along the stages, and which way.
  struct StageKey {
    const char *binding;
    kuki::Key key;
    const char *description;
    int step;
  };
  /// @brief Down moves the fight to the next stage and Up to the one before, as down and up a list.
  /// The arrows, away from the letters the hands rest on to fight, so a change of place is never
  /// pressed by a hand that meant a blow. The stage is swapped with nothing between, as soon as
  /// the new one is ready to draw: it is only the place, and the fight goes on in the new one.
  static constexpr std::array STAGE_KEYS{
    StageKey{"Duel.NextStage", kuki::Key::PageDown, "Next stage", 1},
    StageKey{"Duel.PreviousStage", kuki::Key::PageUp, "Previous stage", -1},
  };
  StageScene stage;
  /// @brief What the match opens on, from `--stage` or the replay being played, until it is built.
  StageId opening{StageId::Alley};
  bool built{};
  /// @brief The stage asked for, built once it is ready (`PrepareStage`) with the last one drawn until
  /// then. Below nought when none is waiting.
  int pendingStage{-1};
  StageMaking making;
  /// Whether the blinking lights were lit last frame, so their glow goes off once as they come on.
  bool blinkWasOn{};
  /// Whether lightning may whiten the screen as well as the street. Off with `--no-flash`.
  /// Seconds since the stage was built, which every flicker is a function of.
  float clock{};
  /// When the next bolt falls, and how far into the one falling now the clock is; below nought
  /// when none is.
  float nextStrike{};
  float strike{-1.f};
  /// A small generator of its own, so the flicker and the lightning need nothing from the rules'
  /// random numbers -- which they must not touch, since a rollback replays them.
  kuki::Random stormRandom{0x9e3779b9u};
  auto Build(const StageId) -> void;
  /// @brief The scene's first directional light, which the stages dress as their sun or moon.
  auto Sun() -> kuki::Light *;
  auto AnimateLights() -> void;
  auto MoveRain() -> void;
  auto Storm(const float) -> void;
};
} // namespace duel
