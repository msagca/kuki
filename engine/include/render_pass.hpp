#pragma once
#include <cstddef>
#include <cstdint>
namespace kuki {
enum class RenderPass : uint8_t {
  /// @brief How much of the sky each pixel's surroundings hide from it, estimated from the depth
  /// prepass and blurred. See `AmbientOcclusion`.
  ///
  /// Between the prepass and the scene pass rather than over the finished picture, because what it
  /// darkens is the indirect light alone: the scene pass reads it and scales its ambient terms, so a
  /// crease in sunlight is shaded by the sun's shadow and a crease in shade by this, and the two are
  /// never laid one over the other.
  AmbientOcclusion,
  BlurEffect,
  BrightPassFilter,
  /// @brief The end of the chain in one pass: the bloom added, the picture exposed and tone mapped,
  /// then graded, with whatever the game is doing to the whole picture laid over it -- a flash, an
  /// impact frame, speed lines, a smear from the centre.
  ///
  /// One pass rather than three because each step reads only its own pixel of the step before (and
  /// the half-size bloom), so a target written by one only to be read back by the next, pixel for
  /// pixel, was two full-screen round trips spent on nothing. The grade comes after the curve, in
  /// display space, because each of its effects is a statement about the picture rather than about
  /// the light in the scene: a grade that pushes the darks towards blue means the darks as they are
  /// seen, and a white flash is white on the screen whatever the exposure was.
  ///
  /// Each part keeps its off switch. The bloom is added only while `BrightPassFilter` and
  /// `BlurEffect` run, which is what the bloom setting stands down; the grade and the effects are
  /// the identity in a scene with no `Stylization` or `ScreenEffects`; and under a lighting debug
  /// view the picture is handed on as the scene pass wrote it, unexposed and uncurved.
  Composite,
  /// @brief A shallow focus: what is nearer or further than the band in focus blurred by how far it
  /// is from it. See `DepthOfField`.
  ///
  /// After the volumetric fog, so the haze is blurred with the hill it hangs over rather than drawn
  /// sharp across a soft one, and before the bloom and tone mapping, so a blurred light still glows
  /// and is mapped as the rest of the picture is.
  DepthOfField,
  DepthPrepass,
  /// @brief The multisampled scene resolved, and the lines a cel is inked with, found in the depth
  /// buffer and drawn over it.
  ///
  /// The resolve is here rather than a pass of its own because the ink reads the resolved colour at
  /// its own pixel and nothing else: averaging the samples in the shader that inks them saves the
  /// full-size target the two used to pass between them. Stood down, it resolves and draws no lines.
  /// The anti-aliasing is the multisampling itself, so there is no filter missing from either.
  ///
  /// Ahead of the particles and the air rather than at the end of the chain, both on purpose. The
  /// lines come from the depth of solid things, and a particle has none to give: drawn after the
  /// particles, every raindrop in front of a figure would be crossed by the figure's outline. And the
  /// fog that follows hazes a distant line as it hazes the wall the line is drawn on, which is what
  /// keeps a far backdrop from being drawn with the same weight of ink as the figures in front of it.
  Ink,
  /// @brief The entities that live on the GPU alone, moved by their kernels. See `GpuArchetype`.
  ///
  /// Ahead of every pass that draws, each of which reads the matrices and tints it leaves in video
  /// memory. It runs nothing in a game with no such entities. Stood down, they stand still.
  Kernels,
  /// @brief Text drawn over the finished picture, in the window's own pixels.
  ///
  /// Last in the chain and after tone mapping on purpose: a caption is not part of the shot. It is
  /// not lit, not exposed, and not tone mapped, so it reads the same whatever the scene is doing --
  /// which is what a clock has to do, and what putting it in the scene could not give it.
  Overlay,
  /// @brief Every particle emitter in the scene, moved a step and drawn over the shaded picture.
  ///
  /// After the scene is resolved and before the air is laid over it, and both halves of that are
  /// deliberate. After, because the quads are blended onto a finished picture and tested against a
  /// depth buffer that has to exist first. Before, because everything downstream of the fog pass is
  /// what makes a spark look like one: the haze dims it with distance and the bloom chain gives it
  /// the glow that says it is bright rather than merely orange.
  Particles,
  /// @brief A level surface mirrored in screen space, where the scene has one. See
  /// `PlanarReflection`.
  ///
  /// After the ink, so a figure's reflection is inked as the figure is, and before the particles,
  /// whose depth is not in the buffer the rays walk: a raindrop is not reflected, and drawn after
  /// this, it falls over the reflection rather than being smeared into it.
  PlanarReflection,
  ProbeTrace,
  Scene,
  ShadowMap,
  /// @brief The sky worked out from the scene's `Sky` and sun: a small table of it seen from the
  /// scene, and the nine spherical harmonics it lights the scene by.
  ///
  /// First in the frame, ahead of everything that reads it -- the scene pass draws the sky from the
  /// table and lights by the harmonics, the clouds and the fog light their air by both -- and only
  /// when the sky or the sun has changed, so most frames it does nothing. It never waits on the GPU:
  /// the tables are made once at a fixed size and written in the frame's own command list. Stood
  /// down, it leaves what it last wrote, so the sky stops following the scene rather than vanishing.
  Sky,
  SpotShadowMap,
  /// @brief A cloud layer marched through the atmosphere, where a scene has one of each.
  ///
  /// Gathered at its own resolution rather than the viewport's, which is why it is a pass of its
  /// own rather than a step inside the one below: a cloud is a smooth thing seen across the whole
  /// sky, and marching it per pixel would cost several times what the rest of the frame does.
  VolumetricClouds,
  /// @brief The air between the camera and the scene laid over the picture: the clouds behind it,
  /// the distance haze, and the air `VolumetricScatter` lit, read at each pixel's depth.
  ///
  /// After the clouds and the scatter deliberately: a shaft is broken by the cloud that stands in
  /// front of the sun, so the cloud has to be known first, and the air is applied in one place and
  /// one order -- cloud behind, then haze in front.
  VolumetricFog,
  /// @brief The light the scene's own air scatters towards the camera, and how much of what is
  /// behind it the air hides, in a volume of cells over the view.
  ///
  /// A pass of its own rather than a step inside `VolumetricFog` for the clouds' reason: it is the
  /// costly half of the fog, and a haze has no edges of its own, so its cells are a fraction of the
  /// screen across, lit once each by the sun and every lamp that reaches them, and `VolumetricFog`
  /// reads a pixel's air out of them at its depth. How large the cells are is `FogQuality`'s, and
  /// whether the lamps light the air `Renderer::SetFogLamps`'s.
  VolumetricScatter
};
/// @brief How many passes the enum names, for anything that keeps one entry per pass.
///
/// Derived from the last enumerator rather than added to the enum as a sentinel, so that a `Count`
/// can never be mistaken for a pass, switched on, or run.
inline constexpr size_t RENDER_PASS_COUNT = static_cast<size_t>(RenderPass::VolumetricScatter) + 1;
/// @brief Whether a graph cannot do without a pass: the sky, the depth prepass, the scene pass, the
/// ink (which resolves the scene's samples), the composite and the overlay. Every other pass may be
/// left out of a game's graph (`PassSet::Without`).
constexpr auto IsRequiredPass(const RenderPass pass) -> bool {
  switch (pass) {
  case RenderPass::Sky:
  case RenderPass::DepthPrepass:
  case RenderPass::Scene:
  case RenderPass::Ink:
  case RenderPass::Composite:
  case RenderPass::Overlay:
    return true;
  default:
    return false;
  }
}
/// @brief Which passes a game's graph holds (`ApplicationDescription::passes`). Every pass is the
/// engine's; a game picks among them.
///
/// `DEFAULT_PASSES` is every pass but `RenderPass::ProbeTrace`, which a game asks for with
/// `With<RenderPass::ProbeTrace>()`. A game leaves out what it never shows with `Without`, as one
/// with no water drops `RenderPass::PlanarReflection`: a pass that is not in the graph is not stood
/// down but absent, so it costs nothing at all -- not the copy a pass that is turned off still
/// makes of the picture, not its targets' memory, and not its pipelines at launch -- and the
/// settings menu does not list it.
///
/// The passes are template arguments so that a mistake is refused at compile time: leaving out a
/// pass the graph cannot do without (`IsRequiredPass`), or one of the bloom's two passes without the
/// other.
class PassSet {
public:
  constexpr PassSet() = default;
  /// @brief This set with these passes too.
  template <RenderPass... Passes>
  constexpr auto With() const -> PassSet {
    auto set = *this;
    ((set.mask |= Bit(Passes)), ...);
    return set;
  }
  /// @brief This set without these passes.
  template <RenderPass... Passes>
  constexpr auto Without() const -> PassSet {
    static_assert((!IsRequiredPass(Passes) && ...), "a graph cannot do without this pass -- only the passes IsRequiredPass is false for may be left out");
    static_assert(((Passes == RenderPass::BrightPassFilter) || ...) == ((Passes == RenderPass::BlurEffect) || ...), "the bloom is two passes -- leave out RenderPass::BrightPassFilter and RenderPass::BlurEffect together, or neither");
    auto set = *this;
    ((set.mask &= ~Bit(Passes)), ...);
    return set;
  }
  /// @brief Whether the set holds a pass.
  constexpr auto Has(const RenderPass pass) const -> bool {
    return (mask & Bit(pass)) != 0;
  }
  /// @brief Every pass.
  static constexpr auto All() -> PassSet {
    PassSet set;
    set.mask = (uint64_t{1} << RENDER_PASS_COUNT) - 1;
    return set;
  }
  constexpr auto operator==(const PassSet &) const -> bool = default;
private:
  static constexpr auto Bit(const RenderPass pass) -> uint64_t {
    return uint64_t{1} << static_cast<size_t>(pass);
  }
  uint64_t mask{};
};
static_assert(RENDER_PASS_COUNT <= 64, "PassSet keeps a pass a bit of one 64-bit mask");
/// @brief The passes a game's graph holds unless it says otherwise: all but the probe trace.
inline constexpr PassSet DEFAULT_PASSES = PassSet::All().Without<RenderPass::ProbeTrace>();
} // namespace kuki
