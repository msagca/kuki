#include <engine_config.hpp>
#include <filesystem>
#include <fstream>
#include <launch_path.hpp>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>
namespace kuki {
namespace {
constexpr auto CONFIG_FILE_NAME = "kuki.config.json";
} // namespace
auto EngineConfig::GetPath() -> std::filesystem::path {
  return GetUserDataPath() / CONFIG_FILE_NAME;
}
auto EngineConfig::Load() -> EngineConfig {
  EngineConfig config;
  const auto path = GetPath();
  std::error_code error;
  if (!std::filesystem::exists(path, error))
    return config;
  std::ifstream stream(path);
  if (!stream) {
    spdlog::warn("[Config] Could not open {}", path.string());
    return config;
  }
  try {
    const auto json = nlohmann::json::parse(stream);
    const auto Flag = [&](const char *name, bool &value) {
      if (const auto it = json.find(name); it != json.end() && it->is_boolean())
        value = it->get<bool>();
    };
    Flag("fullscreen", config.fullscreen);
    Flag("vsync", config.vsync);
    Flag("shadows", config.shadows);
    Flag("bloom", config.bloom);
    Flag("volumetrics", config.volumetrics);
    Flag("fogLamps", config.fogLamps);
    Flag("reflections", config.reflections);
    Flag("ambientOcclusion", config.ambientOcclusion);
    Flag("depthOfField", config.depthOfField);
    Flag("secondaryMotion", config.secondaryMotion);
    Flag("skinScattering", config.skinScattering);
    Flag("showFrameRate", config.showFrameRate);
    Flag("showTimings", config.showTimings);
    // By name, so that a level added between two others reads back as itself.
    if (const auto it = json.find("lighting"); it != json.end() && it->is_string()) {
      const auto name = it->get<std::string>();
      config.lighting = name == "low" ? LightingQuality::Low : name == "medium" ? LightingQuality::Medium
                                                                              : LightingQuality::High;
    }
    if (const auto it = json.find("screenshot"); it != json.end() && it->is_string()) {
      const auto name = it->get<std::string>();
      config.screenshot = name == "picture" ? ScreenshotContent::Picture : name == "pointer" ? ScreenshotContent::Pointer
                                                                                             : ScreenshotContent::Interface;
    }
    if (const auto it = json.find("fog"); it != json.end() && it->is_string()) {
      const auto name = it->get<std::string>();
      config.fog = name == "low" ? FogQuality::Low : name == "medium" ? FogQuality::Medium
                                                                      : FogQuality::High;
    }
    // By the sample count, which is what the setting means to anyone reading the file; a count the
    // enum has no mode for keeps the default.
    if (const auto it = json.find("antiAliasing"); it != json.end() && it->is_number_integer())
      for (const auto mode : {AntiAliasingMode::None, AntiAliasingMode::MSAA2x, AntiAliasingMode::MSAA4x, AntiAliasingMode::MSAA8x})
        if (SampleCount(mode) == it->get<int>())
          config.antiAliasing = mode;
  } catch (const nlohmann::json::exception &exception) {
    spdlog::warn("[Config] Malformed {}, using defaults: {}", path.string(), exception.what());
    return {};
  }
  return config;
}
auto EngineConfig::Save() const -> bool {
  const auto path = GetPath();
  nlohmann::json json;
  json["fullscreen"] = fullscreen;
  json["vsync"] = vsync;
  json["antiAliasing"] = SampleCount(antiAliasing);
  json["shadows"] = shadows;
  json["bloom"] = bloom;
  json["volumetrics"] = volumetrics;
  json["reflections"] = reflections;
  json["ambientOcclusion"] = ambientOcclusion;
  json["depthOfField"] = depthOfField;
  json["secondaryMotion"] = secondaryMotion;
  json["skinScattering"] = skinScattering;
  json["lighting"] = lighting == LightingQuality::Low ? "low" : lighting == LightingQuality::Medium ? "medium"
                                                                                                   : "high";
  json["fog"] = fog == FogQuality::Low ? "low" : fog == FogQuality::Medium ? "medium"
                                                                           : "high";
  json["fogLamps"] = fogLamps;
  json["showFrameRate"] = showFrameRate;
  json["screenshot"] = screenshot == ScreenshotContent::Picture ? "picture" : screenshot == ScreenshotContent::Pointer ? "pointer"
                                                                                                                       : "interface";
  json["showTimings"] = showTimings;
  // The user's data folder does not exist until something is first kept in it.
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  std::ofstream stream(path);
  if (!stream) {
    spdlog::error("[Config] Could not write {}", path.string());
    return false;
  }
  stream << json.dump(2) << '\n';
  spdlog::info("[Config] Saved {}", path.string());
  return true;
}
} // namespace kuki
