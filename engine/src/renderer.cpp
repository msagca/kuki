#include <render_pass.hpp>
#include <renderer.hpp>
#include <span>
#include <string>
namespace kuki {
auto Renderer::ExecutePass(const RenderPass pass, std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  if (!IsPassEnabled(pass))
    return BypassPass(pass, inputs, outputs);
  switch (pass) {
  case RenderPass::BrightPassFilter:
    return ApplyBrightPassFilter(inputs, outputs);
  case RenderPass::BlurEffect:
    return ApplyBlurEffect(inputs, outputs);
  case RenderPass::Composite:
    return ApplyComposite(inputs, outputs);
  case RenderPass::Overlay:
    return ApplyOverlay(inputs, outputs);
  case RenderPass::DepthPrepass:
    return CreateDepthPrepass(inputs, outputs);
  case RenderPass::ShadowMap:
    return CreateShadowMap(inputs, outputs);
  case RenderPass::SpotShadowMap:
    return CreateSpotShadowMap(inputs, outputs);
  case RenderPass::ProbeTrace:
    return TraceProbes(inputs, outputs);
  case RenderPass::Kernels:
    return RunKernels(inputs, outputs);
  case RenderPass::Sky:
    return UpdateSky(inputs, outputs);
  case RenderPass::VolumetricClouds:
    return MarchClouds(inputs, outputs);
  case RenderPass::VolumetricFog:
    return ApplyVolumetricFog(inputs, outputs);
  case RenderPass::VolumetricScatter:
    return ScatterFog(inputs, outputs);
  case RenderPass::Particles:
    return DrawParticles(inputs, outputs);
  case RenderPass::Ink:
    return ApplyInk(inputs, outputs);
  case RenderPass::PlanarReflection:
    return ApplyPlanarReflection(inputs, outputs);
  case RenderPass::AmbientOcclusion:
    return ApplyAmbientOcclusion(inputs, outputs);
  case RenderPass::DepthOfField:
    return ApplyDepthOfField(inputs, outputs);
  default:
    return RenderScene(inputs, outputs);
  }
}
auto Renderer::BypassPass(const RenderPass pass, std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  switch (pass) {
  // Nothing at all. The probe field is not a target and not remade each frame, so standing this
  // down leaves it exactly where it was -- which is what "off" should mean for a running average:
  // the light stops following the scene, and what it had already gathered stays to be looked at.
  case RenderPass::ProbeTrace:
    return;
  // Nothing: what they move stands where it was left.
  case RenderPass::Kernels:
    return;
  // Nothing, for the same reason: the sky's table and harmonics are the backend's, not targets, and
  // what was last worked out is the sky the scene keeps until the pass runs again.
  case RenderPass::Sky:
    return;
  // Also nothing, and for a related reason: these two are read by nobody but the composite, which
  // adds the bloom only while both run, so whatever they hold while they are stood down is never
  // sampled. Clearing them would be work done to produce a value no one reads. They are what the
  // bloom setting stands down, so turning bloom off saves their cost and not only their glow.
  case RenderPass::BrightPassFilter:
  case RenderPass::BlurEffect:
    return;
  // Nothing either, and the one pass that reads this one is what makes that safe: the fog pass asks
  // whether the clouds are running before it samples them, so a buffer left holding the last frame
  // it was filled in is a buffer nobody opens. Clearing it would be the tidier-looking answer and a
  // full-screen write per frame to produce zeroes that go unread.
  case RenderPass::VolumetricClouds:
    return;
  // Nothing, for the same reason: the fog pass lays the volume over the picture only when it was
  // built this frame, and asks before it samples it.
  case RenderPass::VolumetricScatter:
    return;
  // Nothing, for the clouds' reason: the scene pass asks whether the occlusion ran this frame before
  // it reads the target, so whatever a stood-down pass leaves in it is never opened. A clear would
  // be a full-screen write of ones nobody reads.
  case RenderPass::AmbientOcclusion:
    return;
  // Emptied. A depth target clears to the far plane, which is the honest neutral for all three: a
  // shadow map that reaches nothing shadows nothing, and a prepass that found no surfaces occludes
  // none. The scene pass is here too, and clearing it is the whole of what disabling it can mean.
  case RenderPass::DepthPrepass:
  case RenderPass::ShadowMap:
  case RenderPass::SpotShadowMap:
  case RenderPass::Scene:
    return BypassClear(outputs);
  // Everything else stands in the middle of a chain and is handed a picture to work on, so passing
  // that picture through unaltered is what not running amounts to.
  //
  // The particle pass is one of these, and standing it down freezes the simulation as well as
  // hiding it: the particles are stepped by the pass that draws them, so they are found exactly
  // where they were left when it is switched back on.
  default:
    return BypassCopy(inputs, outputs);
  }
}
} // namespace kuki
