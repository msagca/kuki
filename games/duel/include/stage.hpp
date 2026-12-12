#pragma once
#include <array>
#include <asset.hpp>
#include <cstdint>
#include <future>
#include <glm/ext/vector_float3.hpp>
#include <id.hpp>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>
namespace kuki {
class Application;
} // namespace kuki
namespace duel {
/// @brief The places a match can be fought in.
enum class StageId : uint8_t {
  /// @brief A back street at night in the rain, under neon.
  Alley,
  /// @brief A temple courtyard at sunset, blossom in the air.
  Temple,
  /// @brief A roof among the towers at dusk, the city lighting up.
  Rooftop,
  /// @brief A mountain shrine in falling snow, a fire burning.
  Shrine
};
inline constexpr std::array STAGE_NAMES{"alley", "temple", "rooftop", "shrine"};
inline constexpr auto STAGE_COUNT = STAGE_NAMES.size();
/// @brief The stage a name on the command line means, if it means one.
auto FindStage(const std::string_view) -> std::optional<StageId>;
/// @brief A light the stage's system keeps moving: a fire that flickers, a beacon that blinks, a
/// sign that stutters. Where it is and how bright it is meant to be, so it can be put back.
struct StageLight {
  enum class Kind : uint8_t {
    Steady,
    Flicker,
    Blink,
    Stutter
  };
  kuki::EntityID entity{};
  Kind kind{Kind::Steady};
  float intensity{};
};
/// @brief Rain that keeps its near side a set way in front of the camera, however far back the
/// camera stands. Its box runs from `back` to `gap` short of the camera, and its rate follows the
/// box's footprint at `density` drops a second on each square metre.
struct StageRain {
  kuki::EntityID emitter{};
  /// @brief How far back the rain reaches, the z of what hides anything further.
  float back{};
  /// @brief How far in front of the camera the rain stops: a drop that falls past the lens is drawn
  /// the size of the screen.
  float gap{};
  float density{};
};
/// @brief What a built stage leaves behind for its system: the entities to take away when another
/// stage is built, and what is to be kept moving while this one stands.
struct StageScene {
  StageId id{};
  std::vector<kuki::EntityID> entities;
  std::vector<StageLight> lights;
  /// @brief The sun's colour and strength as the stage set them, for an event -- a flash of
  /// lightning -- to return to.
  glm::vec3 sunColour{1.f};
  float sunIntensity{};
  /// @brief Whether lightning strikes here.
  bool storm{};
  /// @brief A glow that goes off with the blinking lights, where the stage has one.
  kuki::EntityID blinkGlow{};
  /// @brief The rain, where it rains.
  StageRain rain{};
};
/// @brief Builds a stage into the scene, setting the sky, the air, the sun and the look to suit it.
///
/// The sky, the air, the clouds, the sun, the camera and the look are the scene's own and stay from
/// one stage to the next; a stage only sets them. Everything else it makes -- its parts, its lamps,
/// its weather -- is listed in what it returns, for whoever builds the next stage to take away.
///
/// The first time a stage is built its meshes and materials are made too (`MakeStageParts`), and
/// kept: a launch makes only the stage it opens on. One to be built while another is being drawn is
/// prepared first (`PrepareStage`).
auto BuildStage(kuki::Application &, const StageId) -> StageScene;
/// @brief A stage's meshes and materials being made on a worker.
struct StageMaking {
  std::future<std::vector<std::unique_ptr<kuki::Asset>>> assets;
};
/// @brief Has a stage made, on a worker, and uploaded, so that it can be built in the place of
/// another with no frame between them: asked each frame until it is.
/// @return Whether it is ready to build.
auto PrepareStage(kuki::Application &, const StageId, StageMaking &) -> bool;
/// @brief Takes a stage's own entities out of the scene.
auto ClearStage(kuki::Application &, StageScene &) -> void;
} // namespace duel
