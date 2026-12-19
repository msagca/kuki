#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random.hpp>
#include <street_flaws.hpp>
#include <street_network.hpp>
#include <vector>
namespace kuki {
auto ScatterFlaws(const StreetNetwork &network, const FlawSettings &settings) -> std::vector<StreetFlaw> {
  std::vector<StreetFlaw> flaws;
  const auto links = network.GetLinks();
  // Clear of the streets that meet at a node, where cars turn.
  const auto Clear = [&](const uint32_t node) {
    auto widest = .0f;
    for (const auto &end : network.GetEnds(node))
      widest = std::max(widest, links[end.link].width);
    return .5f * widest + StreetFlaw::MAX_LENGTH;
  };
  for (uint32_t link = 0; link < links.size(); ++link) {
    const auto &street = links[link];
    const auto worse = street.roughness - settings.from;
    const auto start = Clear(street.from);
    const auto room = street.length - start - Clear(street.to);
    if (worse <= .0f || room <= .0f)
      continue;
    Random random(street.key, settings.seed);
    const auto expected = settings.density * worse * room * street.width / 100.f;
    const auto count = static_cast<uint32_t>(expected + random.Float());
    for (uint32_t i = 0; i < count; ++i) {
      StreetFlaw flaw{.link = link};
      // One to each of as many equal pieces, so that they are in order and do not all lie in one place.
      flaw.along = start + room * (static_cast<float>(i) + random.Float()) / static_cast<float>(count);
      flaw.length = random.Range(.5f, 1.8f);
      flaw.width = std::min(random.Range(.4f, 1.4f), .5f * street.width);
      flaw.across = random.Range(-.5f, .5f) * (street.width - flaw.width);
      const auto size = random.Range(.3f, 1.f) * std::min(.012f * street.roughness, .12f);
      flaw.height = random.Chance(settings.bumps) ? .6f * size : -size;
      flaws.push_back(flaw);
    }
  }
  return flaws;
}
auto FastestOn(const float roughness) -> float {
  // The jolt of a ride, in metres a second each second each second, from the roughness in metres a kilometre
  // and the speed in kilometres an hour: the fit of Chen, Zhao and Yang, who give what is tolerable too. They
  // fitted it up to a roughness of 5 and a speed of 120, beyond which it is only a guess.
  constexpr auto TOLERABLE = 18.4f;
  const auto Jolt = [&](const float speed) {
    return .58683f * roughness * speed * (.022259f + speed * (.001727f - speed * 8.09982e-6f));
  };
  auto high = 120.f;
  if (Jolt(high) <= TOLERABLE)
    return std::numeric_limits<float>::max();
  auto low = .0f;
  for (auto i = 0; i < 24; ++i) {
    const auto middle = .5f * (low + high);
    (Jolt(middle) < TOLERABLE ? low : high) = middle;
  }
  return low / 3.6f;
}
} // namespace kuki
