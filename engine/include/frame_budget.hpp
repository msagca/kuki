#pragma once
#include <array>
#include <concepts>
#include <cstddef>
#include <render_pass.hpp>
#include <source_location>
#include <string_view>
namespace kuki {
/// @brief What a frame may spend, in milliseconds, of the CPU and, separately, of the GPU: 60 fps on
/// the reference machine (RTX 3070, i5-3470) in a Release build.
///
/// Split into shares that add up to no more than this, each held by what spends it: the engine's
/// own frame work (`ENGINE_CPU_SHARE`), each system's (`CPU_SHARE`, summed by `SystemApplication`)
/// and each render pass's (`GPU_SHARES`). Waiting on the OS, the driver or the display is outside
/// it, and so is not counted against any share. `--budget-check` measures a run against them.
inline constexpr float FRAME_BUDGET_MS = 16.f;
/// @brief The CPU the engine's own frame work may take besides the systems: input, and the frame's
/// begin and present less their waits.
///
/// About a tenth of a millisecond a frame once a scene is loaded, but polling the window's events
/// now and then takes two or three. Loading is in no share: `WorkQueue` does it in what the rest of a
/// frame leaves.
inline constexpr float ENGINE_CPU_SHARE = 2.f;
/// @brief Whether a system says what share of the CPU budget its frame takes: its `Tick`, `Update`
/// and `LateUpdate` at one tick a frame, in milliseconds.
template <typename T>
concept HasCpuShare = requires {
  { T::CPU_SHARE } -> std::convertible_to<float>;
};
/// @brief A system's name and its `CPU_SHARE`, as `SystemApplication` lists them for
/// `--budget-check`.
struct SystemShare {
  std::string_view name;
  float cpu{};
};
/// @brief Each render pass's share of the GPU budget, by `RenderPass`, in milliseconds.
///
/// Set from each pass's time run alone and at a held clock, as `--budget-check` measures it, at
/// 2560×1377 on the reference machine: the most any of the games asks of it in a typical frame, over
/// every stage of the duel and some thirty maps of the frontier, with room above. `Sky` has what it
/// costs in a frame the sky changed, and is nought in the rest. What the table leaves of the budget is
/// headroom: passes timed one at a time lose the overlap the GPU finds between them, and a frame
/// that keeps to the shares that way keeps to them with room when they overlap.
///
/// `VolumetricScatter` has what the fog costs at `FogQuality::High`, above its default, as that is what
/// a machine with room to spare is given at its first start.
///
/// `ProbeTrace` runs only in a game that asks for a probe field (`RenderPass::ProbeTrace` in `ApplicationDescription::passes`),
/// so its share is left out of `GPU_SHARE_TOTAL`, which the default graph's passes must hold: a game
/// that traces the field gives as much up in passes it leaves out or turns down.
inline constexpr std::array<float, RENDER_PASS_COUNT> GPU_SHARES = [] {
  std::array<float, RENDER_PASS_COUNT> shares{};
  const auto Set = [&](const RenderPass pass, const float millis) { shares[static_cast<size_t>(pass)] = millis; };
  Set(RenderPass::AmbientOcclusion, 1.5f);
  Set(RenderPass::BlurEffect, .3f);
  Set(RenderPass::BrightPassFilter, .1f);
  Set(RenderPass::Composite, .3f);
  Set(RenderPass::DepthOfField, .9f);
  Set(RenderPass::DepthPrepass, .2f);
  Set(RenderPass::Ink, .3f);
  Set(RenderPass::Kernels, .5f);
  Set(RenderPass::Overlay, .1f);
  Set(RenderPass::Particles, .5f);
  Set(RenderPass::ProbeTrace, 1.2f);
  Set(RenderPass::PlanarReflection, 2.6f);
  Set(RenderPass::Scene, 4.f);
  Set(RenderPass::ShadowMap, .3f);
  Set(RenderPass::Sky, .5f);
  Set(RenderPass::SpotShadowMap, .1f);
  Set(RenderPass::VolumetricClouds, 2.2f);
  Set(RenderPass::VolumetricFog, .3f);
  Set(RenderPass::VolumetricScatter, .8f);
  return shares;
}();
/// @brief The GPU shares of the default graph's passes added up, which the budget has to hold:
/// every pass's but `ProbeTrace`'s, which runs only in a game that asks for it.
inline constexpr float GPU_SHARE_TOTAL = [] {
  auto total = .0f;
  for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
    if (static_cast<RenderPass>(pass) != RenderPass::ProbeTrace)
      total += GPU_SHARES[pass];
  return total;
}();
static_assert(GPU_SHARE_TOTAL <= FRAME_BUDGET_MS, "the render passes' GPU_SHARES add up to more than FRAME_BUDGET_MS -- take the time from another pass's share, or make the pass cheaper");
/// @brief A type's name without its namespace, as the compiler spells it: what a system's profile
/// scope is called, and so how `--budget-check` names one that ran over.
///
/// Read out of `std::source_location`'s function name, which every compiler writes with the type
/// in it, rather than from `typeid`, which on GCC and Clang is mangled.
template <typename T>
constexpr auto TypeName() -> std::string_view {
  std::string_view name = std::source_location::current().function_name();
  // MSVC: `... TypeName<class kuki::RenderingSystem>(void)`. GCC and Clang: `... [T = kuki::RenderingSystem]`.
  if (const auto open = name.find("TypeName<"); open != std::string_view::npos) {
    name.remove_prefix(open + 9);
    name = name.substr(0, name.rfind(">("));
  } else if (const auto equals = name.rfind("T = "); equals != std::string_view::npos) {
    name.remove_prefix(equals + 4);
    name = name.substr(0, name.find_first_of(";]"));
  }
  for (const auto keyword : {std::string_view("class "), std::string_view("struct ")})
    if (name.starts_with(keyword))
      name.remove_prefix(keyword.size());
  if (const auto scope = name.rfind("::"); scope != std::string_view::npos)
    name.remove_prefix(scope + 2);
  return name;
}
} // namespace kuki
