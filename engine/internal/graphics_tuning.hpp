#pragma once
#include <engine_config.hpp>
#include <frame_budget.hpp>
#include <gpu_timings.hpp>
#include <optional>
#include <renderer_capabilities.hpp>
#include <string_view>
namespace kuki {
/// @brief The GPU frame a machine's graphics are chosen to fit: the budget with a fifth of it to
/// spare, as what is measured is the first seconds of one scene, and a busier moment or a heavier
/// scene costs more.
inline constexpr float TUNING_TARGET_MS = FRAME_BUDGET_MS * .8f;
/// @brief Under this the machine has room to spare, and a setting below its highest is raised.
inline constexpr float TUNING_ROOM_MS = FRAME_BUDGET_MS * .5f;
/// @brief What a setting's passes must cost before turning it down is worth what it takes from the
/// picture. A scene with no water has a reflection pass that costs nothing, and losing the
/// reflections there would gain nothing.
inline constexpr float TUNING_WORTH_MS = .2f;
/// @brief One step in choosing the graphics for this machine: the settings to try next, and what
/// was changed, in the words a log says it in.
struct TuningStep {
  EngineConfig config;
  std::string_view change;
};
/// @brief The next settings to try, from the GPU frame they were measured at and each pass's time,
/// or none once they fit.
///
/// Over `TUNING_TARGET_MS`, one setting is turned down a level: the first on a fixed ladder whose
/// passes cost something, from what the eye misses least -- the depth of field, the fog's steps --
/// to what the style leans on most, the shadows last. A ladder rather than the costliest pass
/// first, because what a setting costs is not what it is worth: the anti-aliasing is the costliest
/// thing in many frames, and the jagged edges of a low-poly scene are what the eye sees first.
/// Under `TUNING_ROOM_MS`, one setting is raised a level where it has a level above the default.
/// The caller measures again after each step, and goes back on a raise that took the frame over.
///
/// A setting the renderer cannot act on (`RendererCapabilities`) is left as it is. Plain
/// arithmetic, so it is tested without a device.
auto NextTuningStep(const EngineConfig &, const float frame, const GpuTimings::PassMillis &, const RendererCapabilities &) -> std::optional<TuningStep>;
} // namespace kuki
