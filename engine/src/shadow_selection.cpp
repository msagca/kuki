#include <algorithm>
#include <shadow_selection.hpp>
namespace kuki {
auto SpotShadowLayers::Choose(const std::span<const ShadowCandidate> candidates, const float seconds) -> void {
  // Ranked with a held light's score raised by the bias, so a challenger must clearly outshow it.
  ranked.assign(candidates.begin(), candidates.end());
  for (auto &candidate : ranked)
    if (std::ranges::any_of(layers, [&](const ShadowLayer &layer) { return layer.light == candidate.light && layer.wanted; }))
      candidate.score *= SHADOW_KEEP_BIAS;
  // By score, then by entity, so the same scene chooses the same lights whatever order it was
  // handed them in.
  std::ranges::sort(ranked, [](const ShadowCandidate &a, const ShadowCandidate &b) { return a.score != b.score ? a.score > b.score : a.light < b.light; });
  const auto wanted = std::min<size_t>(MAX_SPOT_SHADOW_LIGHTS, std::ranges::count_if(ranked, [](const ShadowCandidate &each) { return each.score > .0f; }));
  const auto Wanted = [&](const EntityID light) {
    return std::any_of(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(wanted), [&](const ShadowCandidate &each) { return each.light == light; });
  };
  const auto step = SHADOW_FADE_SECONDS > .0f ? std::max(seconds, .0f) / SHADOW_FADE_SECONDS : 1.f;
  for (auto &layer : layers) {
    if (!layer.light)
      continue;
    // A light no longer in the scene has nothing left to fade: its layer is free at once, for the
    // lights of whatever replaced it.
    if (std::ranges::none_of(candidates, [&](const ShadowCandidate &each) { return each.light == layer.light; })) {
      layer = {};
      continue;
    }
    layer.wanted = Wanted(layer.light);
    layer.strength = std::clamp(layer.strength + (layer.wanted ? step : -step), .0f, 1.f);
    if (!layer.wanted && layer.strength <= .0f)
      layer = {};
  }
  // A light that should have a layer and has none takes a free one, starting from no shadow. With
  // none free it waits for one being given up.
  for (size_t i = 0; i < wanted; ++i) {
    const auto light = ranked[i].light;
    if (std::ranges::any_of(layers, [&](const ShadowLayer &layer) { return layer.light == light; }))
      continue;
    const auto free = std::ranges::find_if(layers, [](const ShadowLayer &layer) { return !layer.light; });
    if (free == layers.end())
      break;
    *free = {.light = light, .strength = .0f, .wanted = true};
  }
}
auto SpotShadowLayers::Clear() -> void {
  layers.fill({});
}
auto SpotShadowLayers::GetCount() const -> uint32_t {
  for (auto i = layers.size(); i > 0; --i)
    if (layers[i - 1].light)
      return static_cast<uint32_t>(i);
  return 0;
}
} // namespace kuki
