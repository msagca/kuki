#include <cmath>
#include <fit.hpp>
#include <glm/geometric.hpp>
using namespace kuki;
namespace frontier {
auto RoomOn(const IrregularGrid &grid, const std::span<const CellIndex> cells) -> float {
  return std::round(grid.Radius(cells) * FILL / SIZE_STEP) * SIZE_STEP;
}
auto SizeOf(const Good good) -> PieceSize {
  switch (good) {
  case Good::Wood:
    return {.pitch = {1.28f, .135f, .155f}, .half = {.6f, .08f}, .middle = .13f};
  case Good::Food:
    return {.pitch = {.33f, .235f, .33f}, .half = {.17f, .17f}, .middle = .14f};
  default:
    return {.pitch = {.37f, .132f, .23f}, .half = {.17f, .1f}, .middle = .09f};
  }
}
auto LayOut(const Good good, const float radius) -> PileLayout {
  /// How much of the ground's radius the pile's corners reach to, which leaves room for what holds it.
  constexpr auto WITHIN = .92f;
  const auto size = SizeOf(good);
  const auto Lay = [&](const int across, const int along) {
    return PileLayout{.across = across, .along = along, .half = {static_cast<float>(across - 1) * .5f * size.pitch.x + size.half.x, static_cast<float>(along - 1) * .5f * size.pitch.z + size.half.y}};
  };
  const auto Fits = [&](const PileLayout &layout) { return glm::length(layout.half) <= radius * WITHIN; };
  auto best = Lay(1, 1);
  for (auto across = 1; Fits(Lay(across, 1)); ++across) {
    auto along = 1;
    while (Fits(Lay(across, along + 1)))
      ++along;
    const auto layout = Lay(across, along);
    const auto more = across * along - best.across * best.along;
    if (more > 0 || (more == 0 && std::abs(layout.half.x - layout.half.y) < std::abs(best.half.x - best.half.y)))
      best = layout;
  }
  return best;
}
} // namespace frontier
