#include <anti_aliasing.hpp>
#include <array>
#include <cstddef>
#include <engine_config.hpp>
#include <fog_quality.hpp>
#include <gpu_timings.hpp>
#include <graphics_tuning.hpp>
#include <lighting_quality.hpp>
#include <optional>
#include <render_pass.hpp>
#include <renderer_capabilities.hpp>
#include <string_view>
namespace kuki {
namespace {
  /// @brief A level a setting can be taken to: whether it applies to the settings as they are,
  /// what it changes, and the passes whose time it would save or spend.
  struct Rung {
    std::string_view change;
    bool (*applies)(const EngineConfig &, const RendererCapabilities &);
    void (*apply)(EngineConfig &);
    /// @brief Up to three passes, the rest left at `count`'s end.
    std::array<RenderPass, 3> passes;
    size_t count;
  };
  /// @brief Down, from what the eye misses least. The anti-aliasing is costed by the scene pass, which
  /// is where its samples are shaded, and steps down in two places: from four samples to two early,
  /// as two still smooth most edges, and to none late, as an edge with none is what shows first.
  const std::array DOWN{
    Rung{"depth of field off", [](const EngineConfig &c, const RendererCapabilities &r) { return r.depthOfField && c.depthOfField; }, [](EngineConfig &c) { c.depthOfField = false; }, {RenderPass::DepthOfField}, 1},
    Rung{"fog to medium", [](const EngineConfig &c, const RendererCapabilities &r) { return r.volumetrics && c.volumetrics && c.fog == FogQuality::High; }, [](EngineConfig &c) { c.fog = FogQuality::Medium; }, {RenderPass::VolumetricScatter}, 1},
    Rung{"fog to low", [](const EngineConfig &c, const RendererCapabilities &r) { return r.volumetrics && c.volumetrics && c.fog == FogQuality::Medium; }, [](EngineConfig &c) { c.fog = FogQuality::Low; }, {RenderPass::VolumetricScatter}, 1},
    Rung{"reflections off", [](const EngineConfig &c, const RendererCapabilities &) { return c.reflections; }, [](EngineConfig &c) { c.reflections = false; }, {RenderPass::PlanarReflection}, 1},
    Rung{"ambient occlusion off", [](const EngineConfig &c, const RendererCapabilities &r) { return r.ambientOcclusion && c.ambientOcclusion; }, [](EngineConfig &c) { c.ambientOcclusion = false; }, {RenderPass::AmbientOcclusion}, 1},
    Rung{"anti-aliasing to 4x", [](const EngineConfig &c, const RendererCapabilities &) { return c.antiAliasing == AntiAliasingMode::MSAA8x; }, [](EngineConfig &c) { c.antiAliasing = AntiAliasingMode::MSAA4x; }, {RenderPass::Scene}, 1},
    Rung{"volumetrics off", [](const EngineConfig &c, const RendererCapabilities &r) { return r.volumetrics && c.volumetrics; }, [](EngineConfig &c) { c.volumetrics = false; }, {RenderPass::VolumetricScatter, RenderPass::VolumetricFog, RenderPass::VolumetricClouds}, 3},
    Rung{"lighting to medium", [](const EngineConfig &c, const RendererCapabilities &r) { return r.probeVolume && c.lighting == LightingQuality::High; }, [](EngineConfig &c) { c.lighting = LightingQuality::Medium; }, {RenderPass::ProbeTrace}, 1},
    Rung{"anti-aliasing to 2x", [](const EngineConfig &c, const RendererCapabilities &) { return c.antiAliasing == AntiAliasingMode::MSAA4x; }, [](EngineConfig &c) { c.antiAliasing = AntiAliasingMode::MSAA2x; }, {RenderPass::Scene}, 1},
    Rung{"lighting to low", [](const EngineConfig &c, const RendererCapabilities &r) { return r.probeVolume && c.lighting == LightingQuality::Medium; }, [](EngineConfig &c) { c.lighting = LightingQuality::Low; }, {RenderPass::ProbeTrace}, 1},
    Rung{"bloom off", [](const EngineConfig &c, const RendererCapabilities &) { return c.bloom; }, [](EngineConfig &c) { c.bloom = false; }, {RenderPass::BrightPassFilter, RenderPass::BlurEffect}, 2},
    Rung{"anti-aliasing off", [](const EngineConfig &c, const RendererCapabilities &) { return c.antiAliasing == AntiAliasingMode::MSAA2x; }, [](EngineConfig &c) { c.antiAliasing = AntiAliasingMode::None; }, {RenderPass::Scene}, 1},
    Rung{"shadows off", [](const EngineConfig &c, const RendererCapabilities &) { return c.shadows; }, [](EngineConfig &c) { c.shadows = false; }, {RenderPass::ShadowMap, RenderPass::SpotShadowMap}, 2},
  };
  /// @brief Up, where a setting's default is below its highest: the fog, whose cells are then half
  /// as wide. The rest default to their highest already.
  const std::array UP{
    Rung{"fog to high", [](const EngineConfig &c, const RendererCapabilities &r) { return r.volumetrics && c.volumetrics && c.fog == FogQuality::Medium; }, [](EngineConfig &c) { c.fog = FogQuality::High; }, {RenderPass::VolumetricScatter}, 1},
  };
  auto Cost(const Rung &rung, const GpuTimings::PassMillis &passes) -> float {
    auto cost = .0f;
    for (size_t index = 0; index < rung.count; ++index)
      cost += passes[static_cast<size_t>(rung.passes[index])];
    return cost;
  }
} // namespace
auto NextTuningStep(const EngineConfig &config, const float frame, const GpuTimings::PassMillis &passes, const RendererCapabilities &capabilities) -> std::optional<TuningStep> {
  if (frame > TUNING_TARGET_MS) {
    for (const auto &rung : DOWN)
      if (rung.applies(config, capabilities) && Cost(rung, passes) >= TUNING_WORTH_MS) {
        auto next = config;
        rung.apply(next);
        return TuningStep{next, rung.change};
      }
    return std::nullopt;
  }
  // A raise is tried on any pass that is there to raise: what it costs is learned by measuring it.
  if (frame < TUNING_ROOM_MS)
    for (const auto &rung : UP)
      if (rung.applies(config, capabilities)) {
        auto next = config;
        rung.apply(next);
        return TuningStep{next, rung.change};
      }
  return std::nullopt;
}
} // namespace kuki
