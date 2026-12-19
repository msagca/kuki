#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <gpu_times.hpp>
#include <nlohmann/json.hpp>
#include <optional>
#include <spdlog/spdlog.h>
#include <string>
#include <utility>
#include <vector>
namespace kuki {
auto PassChange::Added() const -> float {
  return after.value_or(.0f) - before.value_or(.0f);
}
auto ComparePasses(const GpuTimes &before, const GpuTimes &after) -> std::vector<PassChange> {
  std::vector<PassChange> changes;
  for (const auto &pass : after.passes) {
    PassChange change{.name = pass.name, .after = pass.millis};
    if (const auto found = std::ranges::find(before.passes, pass.name, &PassTime::name); found != before.passes.end())
      change.before = found->millis;
    changes.push_back(std::move(change));
  }
  for (const auto &pass : before.passes)
    if (!std::ranges::contains(after.passes, pass.name, &PassTime::name))
      changes.push_back({.name = pass.name, .before = pass.millis});
  std::erase_if(changes, [](const PassChange &change) {
    return change.before && change.after && std::abs(change.Added()) <= PASS_CHANGE_MS;
  });
  std::ranges::stable_sort(changes, std::ranges::greater{}, &PassChange::Added);
  return changes;
}
auto WriteGpuTimes(const std::filesystem::path &path, const GpuTimes &times) -> bool {
  auto json = nlohmann::json::object();
  json["width"] = times.width;
  json["height"] = times.height;
  json["frameMillis"] = times.frame;
  auto &passes = json["passes"] = nlohmann::json::array();
  for (const auto &pass : times.passes)
    passes.push_back({{"pass", pass.name}, {"millis", pass.millis}});
  std::ofstream file(path);
  if (!file)
    return false;
  file << json.dump(2) << '\n';
  return static_cast<bool>(file);
}
auto ReadGpuTimes(const std::filesystem::path &path) -> std::optional<GpuTimes> {
  std::ifstream file(path);
  if (!file) {
    spdlog::error("[Budget] Could not open {}", path.string());
    return std::nullopt;
  }
  try {
    const auto json = nlohmann::json::parse(file);
    GpuTimes times{.width = json.at("width").get<int>(), .height = json.at("height").get<int>(), .frame = json.at("frameMillis").get<float>()};
    for (const auto &pass : json.at("passes"))
      times.passes.push_back({.name = pass.at("pass").get<std::string>(), .millis = pass.at("millis").get<float>()});
    return times;
  } catch (const nlohmann::json::exception &exception) {
    spdlog::error("[Budget] {} is not a --budget-report: {}", path.string(), exception.what());
    return std::nullopt;
  }
}
} // namespace kuki
