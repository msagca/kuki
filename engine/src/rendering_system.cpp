#include <algorithm>
#include <anti_aliasing.hpp>
#include <application.hpp>
#include <application_internal.hpp>
#include <array>
#include <asset_type.hpp>
#include <atmosphere_sky.hpp>
#include <camera.hpp>
#include <chrono>
#include <cmath>
#include <command_line.hpp>
#include <cstdint>
#include <cstdlib>
#include <future>
#include <glm/ext/vector_int2.hpp>
#include <overlay.hpp>
#include <screenshot.hpp>
#ifdef KUKI_HAS_DIRECTX
#include <dx_renderer.hpp>
#endif
#include <engine_config.hpp>
#include <enum_traits.hpp>
#include <id.hpp>
#include <light.hpp>
#include <light_limits.hpp>
#include <material_type.hpp>
#include <memory>
#include <profiler.hpp>
#include <queue>
#include <render_pass.hpp>
#include <render_target.hpp>
#include <renderer.hpp>
#include <rendering_system.hpp>
#include <scene.hpp>
#include <skybox_handle.hpp>
#include <skybox_light.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <system.hpp>
#include <target_description.hpp>
#include <texture.hpp>
#include <texture_asset.hpp>
#include <transform.hpp>
#include <utility>
#include <vector>
#include <video_recorder.hpp>
// <windows.h>, reached through the Direct3D 12 renderer's header, defines `DrawText` as
// `DrawTextA`, which would rename the overlay's method where the screenshot notice is drawn.
#ifdef DrawText
#undef DrawText
#endif
namespace kuki {
RenderingSystem::RenderingSystem(Application &app)
  : System(std::in_place_type<RenderingSystem>, app) {}
RenderingSystem::RenderingSystem(RenderingSystem &&) noexcept = default;
RenderingSystem::~RenderingSystem() = default;
auto RenderingSystem::Start() -> void {
  SetRenderer(Internal(app).GetDescription().api);
  {
    const auto arguments = GetCommandLineArguments();
    serialPassesFlag = HasFlag(arguments, SERIAL_PASSES_FLAG);
    if (const auto path = GetFlagValue(arguments, CAPTURE_FLAG))
      capturePath = *path;
    if (const auto content = GetFlagValue(arguments, CAPTURE_UI_FLAG)) {
      if (*content == "none")
        captureContent = ScreenshotContent::Picture;
      else if (*content == "pointer")
        captureContent = ScreenshotContent::Pointer;
      else if (*content != "overlay")
        spdlog::warn("[RenderingSystem] --capture-ui wants none, overlay or pointer, not {}", *content);
    }
    if (const auto frame = GetFlagValue(arguments, CAPTURE_FRAME_FLAG)) {
      try {
        captureFrame = std::max<size_t>(1, std::stoul(*frame));
      } catch (...) {
        spdlog::warn("[RenderingSystem] --capture-frame wants a count, not {}", *frame);
      }
    }
    if (const auto frames = GetFlagValue(arguments, RECORD_FRAMES_FLAG)) {
      try {
        recordFrames = std::max<size_t>(1, std::stoul(*frames));
      } catch (...) {
        spdlog::warn("[RenderingSystem] --record-frames wants a count, not {}", *frames);
      }
    }
    if (const auto path = GetFlagValue(arguments, RECORD_FLAG)) {
      // Looked for now rather than at the first frame, so a run that cannot record says so before it
      // has drawn anything. It then ends at once, failed, as it would for any other reason it could
      // not record: whatever asked for a video is a script waiting for the run to end, not a player.
      recordPath = *path;
      if (VideoRecorder::FindEncoder()) {
        recorder = std::make_unique<VideoRecorder>();
        // One tick a frame while recording, so the video keeps the game's time however slowly the
        // readback lets it be made. From the first tick, so the video starts where the run does.
        Internal(app).SetFixedStep(true);
      } else {
        spdlog::error("[RenderingSystem] --record needs ffmpeg on the PATH, and there is none, so {} was not recorded", *path);
        recordEnded = true;
        Internal(app).SetExitCode(1);
      }
    }
  }
  // The other half of the installation's display preference, applied here rather than left to each
  // application to remember.
  SetToneMapper(EngineConfig::Load().toneMapper);
  if (activeRenderer)
    activeRenderer->LoadAssets(AssetType::Mesh);
  const auto bloomWidth = std::max(1, screenWidth / 2);
  const auto bloomHeight = std::max(1, screenHeight / 2);
  renderGraph = graphBuilder
                  .BeginGraph()
                  .BeginPass(RenderPass::ShadowMap)
                  .AddOutput("ShadowMap", {.format = TargetFormat::DEPTH, .width = SHADOW_MAP_RESOLUTION, .height = SHADOW_MAP_RESOLUTION}, TargetSizing::Fixed)
                  .EndPass()
                  .BeginPass(RenderPass::SpotShadowMap)
                  .AddOutput("SpotShadowMap", {.format = TargetFormat::DEPTH, .type = TargetType::Texture2DArray, .width = SPOT_SHADOW_MAP_RESOLUTION, .height = SPOT_SHADOW_MAP_RESOLUTION, .layers = static_cast<int>(MAX_SPOT_SHADOW_LIGHTS)}, TargetSizing::Fixed)
                  .EndPass()
                  // Depth alone, before anything is shaded: what the occlusion below is found in,
                  // and what every fullscreen pass after the scene reads distance from. It is not
                  // the early-z the name suggests: the scene pass renders against the depth buffer
                  // its own multisampled target carries, not this one.
                  .BeginPass(RenderPass::DepthPrepass)
                  .AddOutput("SceneDepth", {.format = TargetFormat::DEPTH, .width = screenWidth, .height = screenHeight})
                  .EndPass()
                  // The shade in the creases, from the prepass, ahead of the scene pass that scales
                  // its indirect light by it. One channel at the full size, so a crease's shade
                  // lines up with the crease pixel for pixel; the second target is the blur's
                  // half-way point, across before down.
                  .BeginPass(RenderPass::AmbientOcclusion)
                  .AddInput("SceneDepth")
                  .AddOutput("AmbientOcclusion", {.format = TargetFormat::R8, .width = screenWidth, .height = screenHeight, .samples = 1})
                  .AddOutput("AmbientOcclusionBlur", {.format = TargetFormat::R8, .width = screenWidth, .height = screenHeight, .samples = 1})
                  .EndPass()
                  // No `ProbeTrace`: the scene pass's bounce is the ground's (`GroundBounce` in
                  // scene.hlsl), worked out per pixel from the sun and the sky at no cost worth
                  // timing. The probe field it replaced is kept for a game that inserts its trace
                  // (`DXProbeVolume`), and ran a 1.2 ms share of the GPU budget for light a cel
                  // look mostly bands away.
                  .BeginPass(RenderPass::Scene)
                  .AddInput("ShadowMap")
                  .AddInput("SpotShadowMap")
                  .AddInput("AmbientOcclusion")
                  .AddOutput("SceneMulti", {.type = TargetType::Texture2DMulti, .width = screenWidth, .height = screenHeight, .samples = 4, .pickingBuffer = true})
                  .EndPass()
                  // Half the viewport on each axis, which is the one place a resolution is chosen
                  // here rather than inherited. A cloud has no edges of its own -- it is a smooth
                  // thing seen across the whole sky -- so a quarter of the samples is a quarter of
                  // the cost and very nearly the same picture, and the pass that reads this scales
                  // it back up against the depth buffer so it does not bleed across a silhouette.
                  .BeginPass(RenderPass::VolumetricClouds)
                  .AddInput("SceneDepth")
                  .AddOutput("Clouds", {.width = bloomWidth, .height = bloomHeight, .samples = 1}, TargetSizing::ViewportHalf)
                  .EndPass()
                  // The resolved picture and the depth it is tested against, in that order: the pass
                  // blends its quads onto the picture where it lies, so a scene with no emitter in
                  // it costs nothing at all.
                  //
                  // Ahead of the fog rather than after it, so that a spark is dimmed by the air in
                  // front of it and reaches the bright pass along with everything else that glows.
                  // The fog knows the depth of the surface behind a particle and not of the
                  // particle, so it hazes a spark as though it were on the wall behind it -- too
                  // much, by the distance between the two, and never enough to see at the scale of
                  // a room.
                  //
                  // The depth is the prepass's, which is the one single-sampled depth buffer there
                  // is: the scene pass tests against the buffer its own multisampled target
                  // carries, and a view of that cannot be bound beside a single-sampled colour
                  // target. The prepass draws what casts a shadow, so a particle is hidden by
                  // exactly that -- a skinned mesh does not occlude one yet.
                  // The scene resolved, and the lines of a cel, found in the prepass's depth -- which
                  // since the figures were added to it is the depth of everything solid -- drawn over
                  // it in the same pass. Here rather than at the end, so that rain in front of a
                  // figure is not crossed by the figure's outline and the fog hazes a far line as it
                  // hazes the wall behind it.
                  .BeginPass(RenderPass::Ink)
                  .AddInput("SceneMulti")
                  .AddInput("SceneDepth")
                  .AddOutput("SceneInked", {.width = screenWidth, .height = screenHeight, .samples = 1})
                  .EndPass()
                  // A wet street or a polished floor, mirrored by walking rays through the same
                  // depth the ink was found in.
                  .BeginPass(RenderPass::PlanarReflection)
                  .AddInput("SceneInked")
                  .AddInput("SceneDepth")
                  .AddOutput("SceneReflected", {.width = screenWidth, .height = screenHeight, .samples = 1})
                  .EndPass()
                  .BeginPass(RenderPass::Particles)
                  .AddInPlace("SceneReflected", "SceneParticles")
                  .AddInput("SceneDepth")
                  .EndPass()
                  // The scene's own air, marched at half the viewport for the clouds' reason: a haze
                  // has no edges of its own, and the march is most of what the fog costs. The depth
                  // says how far each ray runs, and both shadow maps what the lights reach. Low fog
                  // quality marches a quarter of this target and leaves the rest unread.
                  //
                  // The scene's picture is not read, but is named so that this runs after the scene
                  // pass: the lights are read out of that pass's frame constants, which it leaves
                  // behind, and the depth alone would let this run ahead of it.
                  .BeginPass(RenderPass::VolumetricScatter)
                  .AddInput("SceneMulti")
                  .AddInput("SceneDepth")
                  .AddInput("ShadowMap")
                  .AddInput("SpotShadowMap")
                  .AddOutput("Fog", {.width = bloomWidth, .height = bloomHeight, .samples = 1}, TargetSizing::ViewportHalf)
                  .EndPass()
                  // Everything the air needs laid over the picture at once, in this order: the
                  // picture to put haze in front of, the depth that says how far away each pixel is
                  // and which of the two half-sized buffers' texels belong to it, the clouds behind
                  // it, and the scatter in front.
                  //
                  // Before the bright pass rather than after it, which is what makes a shaft bloom.
                  // A god ray is a bright thing in a dark frame and is exactly what the bloom chain
                  // is for; running this afterwards would leave every beam with a hard edge.
                  .BeginPass(RenderPass::VolumetricFog)
                  .AddInput("SceneParticles")
                  .AddInput("SceneDepth")
                  .AddInput("Clouds")
                  .AddInput("Fog")
                  .AddOutput("SceneVolumetric", {.width = screenWidth, .height = screenHeight, .samples = 1})
                  .EndPass()
                  // The shallow focus, on the picture with its air in it, so the haze over a far
                  // hill softens with the hill; and ahead of the bloom, so a light out of focus
                  // spreads before it glows rather than glowing sharp over a soft picture.
                  .BeginPass(RenderPass::DepthOfField)
                  .AddInput("SceneVolumetric")
                  .AddInput("SceneDepth")
                  .AddOutput("SceneFocused", {.width = screenWidth, .height = screenHeight, .samples = 1})
                  .EndPass()
                  .BeginPass(RenderPass::BrightPassFilter)
                  .AddInput("SceneFocused")
                  .AddOutput("SceneBright", {.width = bloomWidth, .height = bloomHeight, .samples = 1}, TargetSizing::ViewportHalf)
                  .EndPass()
                  .BeginPass(RenderPass::BlurEffect)
                  .AddInput("SceneBright")
                  .AddOutput("SceneBlurred", {.width = bloomWidth, .height = bloomHeight, .samples = 1}, TargetSizing::ViewportHalf)
                  .AddOutput("SceneBlurredPing", {.width = bloomWidth, .height = bloomHeight, .samples = 1}, TargetSizing::ViewportHalf)
                  .AddOutput("SceneBlurredPong", {.width = bloomWidth, .height = bloomHeight, .samples = 1}, TargetSizing::ViewportHalf)
                  .EndPass()
                  // The bloom, the curve, the grade and the game's screen effects, in one pass:
                  // each reads only its own pixel of the one before. See `RenderPass::Composite`.
                  .BeginPass(RenderPass::Composite)
                  .AddInput("SceneFocused")
                  .AddInput("SceneBlurred")
                  .AddOutput("SceneComposite", {.width = screenWidth, .height = screenHeight, .samples = 1})
                  .EndPass()
                  // Last, so the text is laid over a picture that is finished being a picture. A
                  // caption drawn before tone mapping would be exposed and mapped along with the
                  // scene, which is to say it would change brightness according to how bright the
                  // room it is captioning happens to be. Drawn over the composite where it lies, so
                  // a frame with no text costs nothing.
                  .BeginPass(RenderPass::Overlay)
                  .AddInPlace("SceneComposite", "SceneOverlay")
                  .EndPass()
                  .EndGraph();
  if (renderGraph)
    renderGraph->Compile();
}
auto RenderingSystem::Update(float deltaTime) -> void {
  static std::queue<float> times;
  static auto accumulatedTime = 0.f;
  times.push(deltaTime);
  accumulatedTime += deltaTime;
  while (accumulatedTime > 1.f && !times.empty()) {
    auto lastTime = times.front();
    accumulatedTime -= lastTime;
    times.pop();
  }
  fps = times.size();
  ++frameCounter;
  KUKI_PROFILE_SCOPE("Rendering");
  auto scene = Internal(app).GetScene();
  if (!scene) {
    // Drained here as well as at the end, so that a frame with nothing to draw into still finishes
    // the queue rather than letting it accumulate. See the note at the bottom of this function.
    app.GetOverlay().Clear();
    return;
  }
  // Transforms here, because this is the one system every application has: `SystemApplication`
  // takes its systems as template parameters, and a flush done in a system a game may leave out
  // would leave that game with no transform resolution at all -- every entity drawn from an
  // identity `world` matrix, the whole scene stacked at the origin.
  //
  // It belongs here regardless of that. The world matrices are an input to drawing in the same way
  // the camera's view matrix is, they have to be current at this exact point in the frame, and the
  // dirty tracking in `EntityManager` makes a flush after another system's almost free.
  //
  // After the sky's light is adopted, which aims that light by its entity's transform.
  UpdateSkyboxLight(*scene);
  scene->Entities().UpdateComponents<Transform>();
  // Here because this system is in every application and runs every frame, which is all a sweep
  // asks of where it is done: a model removed during the frame keeps its rig until the next.
  scene->SweepRigs();
  // Render at the window's size, asked for every frame rather than once. `SetResolution` debounces:
  // a new size becomes a candidate and is only committed once the same size has been asked for
  // several frames running, so a single request at startup is recorded and never applied. Asking
  // every frame also means a resized window needs no callback of its own.
  if (const auto *context = Internal(app).GetGraphicsContext(); context) {
    const auto [surfaceWidth, surfaceHeight] = context->GetSurfaceSize();
    if (surfaceWidth > 0 && surfaceHeight > 0)
      SetResolution(surfaceWidth, surfaceHeight);
  }
  // What every camera sees, from where its entity now is and the aspect ratio just set: after both,
  // so neither shows a frame late. Every camera rather than the active one, because a game may read
  // another's view -- a minimap, a picture in picture -- and there are seldom more than one or two.
  scene->Entities().ForEach<Camera, WorldMatrix>([](const EntityID, Camera *camera, const WorldMatrix *world) {
    camera->transform = ComputeCameraTransform(*camera, world->matrix);
  });
  // The component is where the values live, and the renderer is where they are read from. Pushed
  // every frame rather than on a change, because a component is edited by whoever holds a pointer to
  // it and there is nothing to notice a change -- and a struct this size copied once a frame is
  // cheaper than any mechanism that would.
  //
  // A scene with no such component leaves the renderer holding what it had, which is what makes this
  // safe to skip: the defaults are already there from construction, and a backend swapped at runtime
  // carries its settings across because they never stopped living on `Renderer`.
  if (activeRenderer) {
    if (const auto *settings = scene->Entities().GetAny<IndirectLighting>())
      activeRenderer->SetIndirectLighting(*settings);
    activeRenderer->SetLightingQuality(lightingQuality);
    activeRenderer->SetFogQuality(fogQuality);
    activeRenderer->SetFogLamps(fogLamps);
    activeRenderer->SetSerializedPassTiming(serialPassesFlag || timingsShown);
    // From the active camera, so that switching cameras switches the view. The renderer keeps
    // reading its own member, which is now a copy of whichever camera is currently looking.
    if (const auto *camera = scene->GetActiveCamera()) {
      activeRenderer->SetLightingDebugView(camera->lightingDebugView);
      activeRenderer->SetProbeDebugView(camera->probeDebugView);
    }
    // Pushed to the graph rather than to the renderer, because what the sample count describes is
    // the scene target -- and the graph is what declared that target and what will hand its size
    // back on the next resize. A copy held on `Renderer` would be a second writer of the same
    // field, and the two would disagree the first time a window was dragged.
    //
    // Asked every frame like the settings above, and free on every frame that changes nothing:
    // `SetTargetSamples` compares the count before it reallocates anything. A scene with no such
    // component leaves the target at whatever the graph declared, which is the four samples this
    // was fixed at before it could be set at all.
    //
    // The override, where one is set, is the player's choice and stands in for the scene's -- and
    // reaches a scene with no such component too, since it is about the machine and not the scene.
    if (renderGraph) {
      const auto *antiAliasing = scene->Entities().GetAny<AntiAliasing>();
      if (antiAliasingOverride)
        renderGraph->SetTargetSamples(*activeRenderer, "SceneMulti", SampleCount(*antiAliasingOverride));
      else if (antiAliasing)
        renderGraph->SetTargetSamples(*activeRenderer, "SceneMulti", SampleCount(antiAliasing->mode));
    }
  }
  if (activeRenderer) {
    {
      KUKI_PROFILE_SCOPE("LoadScene");
      activeRenderer->LoadScene(*scene);
    }
    // Asked for before the graph runs, which is where the copy is recorded: in the overlay's pass
    // for the picture alone, or from the final target as it is presented.
    auto screenshotTaken = false;
    if (renderGraph) {
      if (!capturePath.empty() && capturedFrames < captureFrame)
        ++capturedFrames;
      // Put off while a player's screenshot is out, rather than lost: a capture is waited on.
      if (!capturePath.empty() && capturedFrames == captureFrame && !captureTaken && !screenshotPending) {
        captureTaken = true;
        screenshotTaken = TakeScreenshot(captureContent, capturePath, true);
        if (!screenshotTaken) {
          spdlog::warn("[RenderingSystem] This backend cannot save a frame, so {} was not written", capturePath.string());
          captureSaved = true;
        }
      }
      if (!screenshotTaken && !screenshotPending && app.IsBindingPressed(SCREENSHOT_BINDING))
        screenshotTaken = TakeScreenshot(screenshotContent, ScreenshotPath(Internal(app).GetDescription().name), false);
      // In the bottom corner, where no game's own text is, and left out of the frame a screenshot
      // is taken of, since it would be in the screenshot that follows one.
      screenshotNotice = std::max(screenshotNotice - deltaTime, .0f);
      if (const auto [width, height] = GetResolution(); screenshotNotice > .0f && !screenshotTaken && height > 0) {
        const auto unit = static_cast<float>(height) / 1080.f;
        app.GetOverlay().DrawText("Screenshot saved", {-16.f * unit, -14.f * unit}, 20.f * unit, {1.f, 1.f, 1.f, std::min(1.f, screenshotNotice * 2.f) * .8f}, TextAnchor::BottomRight);
      }
    }
    if (renderGraph)
      renderGraph->Execute(*activeRenderer);
    if (renderGraph) {
      KUKI_PROFILE_SCOPE("PresentTarget");
      activeRenderer->PresentTarget(renderGraph->GetFinalOutputName());
    }
    // After the frame is whole, overlay and all, and before it is presented.
    if (recorder && renderGraph)
      RecordFrame();
    AdvanceScreenshot();
    // Once whatever was asked for last is saved: a capture inside a recording does not cut it short,
    // and a recording does not end a run before the frame a capture is waiting for.
    if (!savedEverything && (!capturePath.empty() || !recordPath.empty()) && SavedEverything()) {
      savedEverything = true;
      // What the frames before it cost, scope by scope, so a run with nobody at the screen can say
      // where the time goes as well as what was drawn. Averages over the frames a scope ran in,
      // which is what the profiler keeps; anything under a hundredth of a millisecond is left out.
      const auto &profiler = Profiler::Get();
      const auto Report = [&](const size_t index, const auto &self) -> void {
        const auto &node = profiler.GetNodes()[index];
        if (node.avgMillis < .01)
          return;
        spdlog::info("[Profile] {:>{}}{} {:.3f} ms avg, {:.3f} max, {} calls a frame", "", node.depth * 2, node.name, node.avgMillis, node.maxMillis, node.lastCalls);
        for (const auto child : node.children)
          self(child, self);
      };
      for (const auto root : profiler.GetRoots())
        Report(root, Report);
      // And what each pass cost the GPU over the last frames read back, in the order the graph runs
      // them: the side of the frame the scopes above cannot see.
      if (const auto *gpu = GetGpuTimings()) {
        // Overlapped unless `--serial-passes` was given, and then a pass's time is right only where
        // the passes around it wait on it; the frame's is right either way.
        spdlog::info("[Profile] GPU {:.3f} ms avg, {:.3f} max, passes {}", gpu->GetFrameMean(), gpu->GetFrameWorst(), gpu->IsSerialized() ? "serialized" : "overlapped (--serial-passes to time each alone)");
        const auto names = EnumTraits<RenderPass>::GetNames();
        renderGraph->ForEachPass([&](const PassID, const RenderPass pass) {
          spdlog::info("[Profile]   {} {:.3f} ms avg, {:.3f} max", names[static_cast<size_t>(pass)], gpu->GetPassMean(pass), gpu->GetPassWorst(pass));
        });
      }
      Internal(app).Quit();
    }
  }
  // Emptied by the frame that drew it, which is what makes the overlay immediate mode: a caption
  // appears for exactly as long as something keeps asking for it, and there is no handle to hold
  // or to forget to release. Here rather than at the top of the frame so that a renderer which
  // never ran -- no scene, no backend -- does not silently swallow what was queued for it.
  app.GetOverlay().Clear();
}
auto RenderingSystem::GetLightingQuality() const -> LightingQuality {
  return lightingQuality;
}
auto RenderingSystem::SetLightingQuality(const LightingQuality quality) -> void {
  lightingQuality = quality;
  if (activeRenderer) {
    activeRenderer->SetLightingQuality(quality);
    activeRenderer->SetPassEnabled(RenderPass::ProbeTrace, quality != LightingQuality::Low);
  }
}
auto RenderingSystem::SetFogQuality(const FogQuality quality) -> void {
  fogQuality = quality;
  if (activeRenderer)
    activeRenderer->SetFogQuality(quality);
}
auto RenderingSystem::SetFogLamps(const bool lamps) -> void {
  fogLamps = lamps;
  if (activeRenderer)
    activeRenderer->SetFogLamps(lamps);
}
auto RenderingSystem::GetAntiAliasingOverride() const -> std::optional<AntiAliasingMode> {
  return antiAliasingOverride;
}
auto RenderingSystem::SetAntiAliasingOverride(const std::optional<AntiAliasingMode> mode) -> void {
  antiAliasingOverride = mode;
}
auto RenderingSystem::RecordFrame() -> void {
  // Not before the targets are the window's size. They are made at the desktop's, before the window
  // has said what it is, and the change waits out `RESOLUTION_DEBOUNCE_FRAMES` -- a recording begun
  // on the first frame ended on the sixth, when the picture shrank by the title bar. The ticks run
  // meanwhile are as fixed as the rest, so the video still starts at the same moment every time.
  if (!recorder->IsOpen() && hasPending)
    return;
  KUKI_PROFILE_SCOPE("Record");
  int width{};
  int height{};
  if (!activeRenderer->ReadTarget(renderGraph->GetFinalOutputName(), recordPixels, width, height)) {
    spdlog::warn("[RenderingSystem] This backend cannot read a frame back, so {} will not be recorded", recordPath.string());
    FinishRecording();
    return;
  }
  if (!recorder->IsOpen()) {
    const auto encoder = VideoRecorder::FindEncoder();
    if (!encoder || !recorder->Start(*encoder, recordPath, width, height, app.TickRate())) {
      FinishRecording();
      return;
    }
    // No waiting on the display, which would only make a slow recording slower.
    if (auto *context = Internal(app).GetGraphicsContext())
      context->HoldVSyncOff();
    spdlog::info("[RenderingSystem] Recording {} frames of {}x{} at {} a second to {}", recordFrames, width, height, app.TickRate(), recordPath.string());
  }
  // A raw stream cannot change size, and scaling every frame back to the first's would hide that the
  // window moved. Better a shorter video that is right.
  if (width != recorder->Width() || height != recorder->Height()) {
    spdlog::warn("[RenderingSystem] The picture went from {}x{} to {}x{}, so the recording ends at frame {}", recorder->Width(), recorder->Height(), width, height, recordedFrames);
    FinishRecording();
    return;
  }
  if (!recorder->Write(recordPixels)) {
    FinishRecording();
    return;
  }
  if (++recordedFrames == recordFrames)
    FinishRecording();
}
auto RenderingSystem::FinishRecording(const bool closing) -> void {
  if (!recorder)
    return;
  // Short of the frames asked for is a failure for whatever was waiting on them, unless the window
  // was closed on it: that is somebody at the screen deciding it was long enough.
  const auto whole = recordedFrames == recordFrames || closing;
  if (recordedFrames > 0 && recorder->Finish() && whole)
    spdlog::info("[RenderingSystem] Saved {} frames to {}", recordedFrames, recordPath.string());
  else {
    spdlog::error("[RenderingSystem] Recorded {} of {} frames, so {} is missing or cut short", recordedFrames, recordFrames, recordPath.string());
    Internal(app).SetExitCode(1);
  }
  recorder.reset();
  recordEnded = true;
  // Neither the clock nor the vsync hold is given back: the run ends with the recording, which is the frame
  // it is told to.
}
auto RenderingSystem::SavedEverything() const -> bool {
  const auto captured = capturePath.empty() || captureSaved;
  const auto recorded = recordPath.empty() || recordEnded;
  return captured && recorded;
}
auto RenderingSystem::Shutdown() -> void {
  // A run closed before the last frame still leaves a video that plays, of the frames it got to.
  FinishRecording(true);
  // And a screenshot being written is finished: the worker reads memory the renderer keeps.
  if (screenshotWrite.valid())
    screenshotWrite.wait();
  if (screenshotPending && activeRenderer)
    activeRenderer->ReleaseScreenshot();
  screenshotPending = false;
  for (auto &renderer : renderers)
    if (renderer)
      renderer->Clear();
}
auto RenderingSystem::GetFPS() const -> size_t {
  return fps;
}
auto RenderingSystem::GetResolution() const -> std::pair<int, int> {
  return {screenWidth, screenHeight};
}
auto RenderingSystem::GetTarget(std::string name) -> RenderTarget * {
  if (!activeRenderer)
    return nullptr;
  if (name.empty() && renderGraph)
    name = renderGraph->GetFinalOutputName();
  return activeRenderer->GetTarget(name);
}
auto RenderingSystem::PickEntity(const int x, const int y) -> EntityID {
  return activeRenderer ? activeRenderer->PickEntity(x, y) : EntityID::Invalid;
}
auto RenderingSystem::LoadAssets(const AssetType type) -> void {
  if (activeRenderer)
    activeRenderer->LoadAssets(type);
}
auto RenderingSystem::GetLightingDebugView() const -> LightingDebugView {
  return activeRenderer ? activeRenderer->GetLightingDebugView() : LightingDebugView::None;
}
auto RenderingSystem::SetLightingDebugView(const LightingDebugView view) -> void {
  if (activeRenderer)
    activeRenderer->SetLightingDebugView(view);
}
auto RenderingSystem::IsPassEnabled(const RenderPass pass) const -> bool {
  // True with no renderer, because the question is what the pipeline is meant to do rather than
  // what it managed to do, and every pass is meant to run until somebody says otherwise.
  return activeRenderer ? activeRenderer->IsPassEnabled(pass) : true;
}
auto RenderingSystem::SetPassEnabled(const RenderPass pass, const bool enabled) -> void {
  if (activeRenderer)
    activeRenderer->SetPassEnabled(pass, enabled);
}
auto RenderingSystem::GetPoolUsage() const -> PoolUsage {
  return activeRenderer ? activeRenderer->GetPoolUsage() : PoolUsage{};
}
auto RenderingSystem::GetProbeDebugView() const -> ProbeDebugView {
  return activeRenderer ? activeRenderer->GetProbeDebugView() : ProbeDebugView::Off;
}
auto RenderingSystem::SetProbeDebugView(const ProbeDebugView view) -> void {
  if (activeRenderer)
    activeRenderer->SetProbeDebugView(view);
}
auto RenderingSystem::GetIndirectLighting() const -> const IndirectLighting & {
  // The defaults, when there is no renderer to ask. A reference has to refer to something, and the
  // honest something is the values a renderer would have started with.
  static constexpr IndirectLighting fallback{};
  return activeRenderer ? activeRenderer->GetIndirectLighting() : fallback;
}
auto RenderingSystem::SetIndirectLighting(const IndirectLighting &settings) -> void {
  if (activeRenderer)
    activeRenderer->SetIndirectLighting(settings);
}
auto RenderingSystem::GetCapabilities() const -> RendererCapabilities {
  auto capabilities = activeRenderer ? activeRenderer->GetCapabilities() : RendererCapabilities{};
  // A backend that could trace a probe field offers its knobs only where the graph traces one,
  // which the default graph does not: they would move nothing on the screen.
  auto traced = false;
  if (renderGraph)
    renderGraph->ForEachPass([&](const auto, const RenderPass pass) { traced = traced || pass == RenderPass::ProbeTrace; });
  capabilities.probeVolume = capabilities.probeVolume && traced;
  return capabilities;
}
auto RenderingSystem::GetGpuTimings() const -> const GpuTimings * {
  return activeRenderer && activeRenderer->GetCapabilities().gpuTimings ? &activeRenderer->GetGpuTimings() : nullptr;
}
auto RenderingSystem::SetTimingsShown(const bool shown) -> void {
  timingsShown = shown;
}
auto RenderingSystem::SetScreenshotContent(const ScreenshotContent content) -> void {
  screenshotContent = content;
}
auto RenderingSystem::TakeScreenshot(const ScreenshotContent content, std::filesystem::path path, const bool capture) -> bool {
  if (!activeRenderer || screenshotPending || !activeRenderer->RequestScreenshot(content == ScreenshotContent::Picture))
    return false;
  screenshotPending = true;
  screenshotIsCapture = capture;
  screenshotFrames = 0;
  screenshotPath = std::move(path);
  screenshotWindow = app.GetWindowSize();
  // Where the pointer is now, not when the frame comes back: the screenshot is of this frame. Not
  // drawn while the game hides it.
  screenshotPointer.reset();
  if (content == ScreenshotContent::Pointer && Internal(app).IsCursorShown())
    screenshotPointer = app.GetMousePosition();
  return true;
}
auto RenderingSystem::AdvanceScreenshot() -> void {
  if (!screenshotPending || !activeRenderer)
    return;
  KUKI_PROFILE_SCOPE("Screenshot");
  const auto Done = [this](const bool written) {
    activeRenderer->ReleaseScreenshot();
    screenshotPending = false;
    if (written)
      spdlog::info("[RenderingSystem] Saved a screenshot to {}", screenshotPath.string());
    else
      spdlog::warn("[RenderingSystem] Could not save a screenshot to {}", screenshotPath.string());
    if (screenshotIsCapture)
      captureSaved = true;
    else if (written)
      screenshotNotice = 2.f;
  };
  if (!screenshotWrite.valid()) {
    const auto pixels = activeRenderer->GetScreenshot();
    if (!pixels) {
      // Back in a few frames; a copy the backend found it could not take never comes back, and is
      // given up after a second's worth rather than holding the binding for good.
      if (++screenshotFrames > 60)
        Done(false);
      return;
    }
    std::optional<glm::ivec2> pointer;
    if (screenshotPointer && screenshotWindow.x > 0 && screenshotWindow.y > 0) {
      // The window's pixels to the frame's, which are the same only while the frame is drawn at the
      // window's size.
      const auto at = *screenshotPointer * glm::vec2(pixels->width, pixels->height) / glm::vec2(screenshotWindow);
      if (at.x >= .0f && at.y >= .0f && at.x < static_cast<float>(pixels->width) && at.y < static_cast<float>(pixels->height))
        pointer = glm::ivec2(at);
    }
    // The system's pointer is drawn about this size against a frame of 1080 rows.
    const auto scale = std::max(1, static_cast<int>(std::lround(static_cast<float>(pixels->height) / 1080.f)));
    screenshotWrite = std::async(std::launch::async, [frame = *pixels, pointer, scale, path = screenshotPath] { return WriteScreenshot(frame, pointer, scale, path); });
    return;
  }
  if (screenshotWrite.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    return;
  Done(screenshotWrite.get());
}
auto RenderingSystem::GetToneMapper() const -> ToneMapper {
  return activeRenderer ? activeRenderer->GetToneMapper() : DEFAULT_TONE_MAPPER;
}
auto RenderingSystem::SetToneMapper(const ToneMapper mapper) -> void {
  if (activeRenderer)
    activeRenderer->SetToneMapper(mapper);
}
auto RenderingSystem::GetUploadBudget() const -> size_t {
#ifdef KUKI_HAS_DIRECTX
  if (auto *dx = dynamic_cast<DXRenderer *>(activeRenderer); dx)
    return dx->GetUploadBudget();
#endif
  return 0;
}
auto RenderingSystem::SetUploadBudget(const size_t bytes) -> void {
#ifdef KUKI_HAS_DIRECTX
  if (auto *dx = dynamic_cast<DXRenderer *>(activeRenderer); dx)
    dx->SetUploadBudget(bytes);
#else
  (void)bytes;
#endif
}
auto RenderingSystem::SetRenderer(const RenderingAPI api) -> void {
  switch (api) {
#ifdef KUKI_HAS_DIRECTX
  case RenderingAPI::DirectX: {
    const auto index = static_cast<uint8_t>(RenderingAPI::DirectX);
    if (!renderers.at(index))
      renderers[index] = std::make_unique<DXRenderer>(app);
    activeRenderer = renderers[index].get();
    break;
  }
#else
  case RenderingAPI::DirectX:
    [[fallthrough]];
#endif
  case RenderingAPI::Vulkan:
    // No renderer, so nothing is drawn. Not reached in practice: `GraphicsContext::Create` refuses
    // the same APIs, and the application stops before any system starts. A second backend adds its
    // renderer here, beside its context there.
    spdlog::error("[RenderingSystem] There is no renderer for {} in this build", ToString(api));
    activeRenderer = nullptr;
    break;
  }
}
auto RenderingSystem::UpdateSkyboxLight(Scene &scene) -> void {
  // Nothing to derive from a sky that is computed, and the dependency runs the other way besides.
  // This reads a light out of the brightest region of an image; an atmosphere has no image, and it
  // is the light that decides what the sky looks like rather than the reverse. Adopting a light
  // here would mean the sun moved because the sky changed, which is backwards, and the guard below
  // could not catch it -- there is no asset id to have already been handled.
  if (scene.Entities().GetAny<AtmosphereSky>())
    return;
  AssetID skyboxAsset{};
  EntityID skyboxEntity{};
  scene.Entities().ForEach<SkyboxHandle>([&](const EntityID id, const SkyboxHandle *handle) {
    if (skyboxAsset || !handle->assetId)
      return;
    skyboxAsset = handle->assetId;
    skyboxEntity = id;
  });
  if (!skyboxAsset || skyboxAsset == derivedSkyboxAsset || !Internal(app).Assets().IsLoaded(skyboxAsset))
    return;
  auto textureAsset = app.GetAsset<TextureAsset>(skyboxAsset);
  if (!textureAsset)
    return;
  derivedSkyboxAsset = skyboxAsset;
  // Into a light the sky's entity already has, and not one added to it: an entity's components are
  // its archetype's. It used to be added, which made this the renderer changing a scene's entities.
  auto light = scene.Entities().GetComponent<Light>(skyboxEntity);
  if (!light) {
    spdlog::info("[RenderingSystem] The sky's entity has no light to adopt a sun into; give its archetype one for that");
    return;
  }
  const auto hadPixels = HasTexturePixels(textureAsset->texture);
  EnsureTexturePixels(textureAsset->texture);
  const auto dominant = ExtractDominantLight(textureAsset->texture);
  if (!hadPixels)
    ReleaseTexturePixels(textureAsset->texture);
  if (!dominant)
    return;
  light->type = LightType::Directional;
  // The light shines down its entity's -Z, so it is the entity that is turned. Nothing else reads
  // a sky's transform: the image is not turned with it.
  if (auto *transform = scene.Entities().GetComponent<Transform>(skyboxEntity)) {
    transform->rotation = LookRotation(dominant->direction);
    scene.Entities().MarkTransformDirty(skyboxEntity);
  }
  light->diffuse = dominant->color;
  light->specular = dominant->color;
  spdlog::info("[RenderingSystem] Adopted a directional light from the skybox");
}
auto RenderingSystem::NearlyEqual(const int a, const int b) -> bool {
  return std::abs(a - b) < RESOLUTION_CHANGE_THRESHOLD;
}
auto RenderingSystem::CommitResolution(const int width, const int height) -> void {
  screenWidth = width;
  screenHeight = height;
  if (activeRenderer && renderGraph)
    renderGraph->ResizeTargets(*activeRenderer, screenWidth, screenHeight);
  spdlog::debug("[RenderingSystem] Resolution now {}x{}", screenWidth, screenHeight);
}
auto RenderingSystem::UpdatePendingResolution(const int width, const int height) -> void {
  if (NearlyEqual(width, screenWidth) && NearlyEqual(height, screenHeight)) {
    hasPending = false;
    return;
  }
  if (!hasPending || !NearlyEqual(width, pendingWidth) || !NearlyEqual(height, pendingHeight)) {
    hasPending = true;
    pendingWidth = width;
    pendingHeight = height;
    pendingSinceFrame = frameCounter;
    return;
  }
  if (frameCounter - pendingSinceFrame < RESOLUTION_DEBOUNCE_FRAMES)
    return;
  hasPending = false;
  CommitResolution(pendingWidth, pendingHeight);
}
auto RenderingSystem::SetResolution(const int width, const int height) -> void {
  if (width > 0 && height > 0)
    UpdatePendingResolution(width, height);
  if (auto scene = Internal(app).GetScene(); scene)
    if (auto camera = scene->GetActiveCamera(); camera) {
      const auto aspectRatio = static_cast<float>(screenWidth) / screenHeight;
      if (camera->aspectRatio != aspectRatio)
        camera->aspectRatio = aspectRatio;
    }
}
} // namespace kuki
