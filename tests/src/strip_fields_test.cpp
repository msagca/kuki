#include <algorithm>
#include <array>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <limits>
#include <map>
#include <planned_streets.hpp>
#include <set>
#include <strip_fields.hpp>
#include <utility>
#include <vector>
using namespace kuki;
namespace {
constexpr uint64_t TOWNS = 4;
struct Farmland {
  LandPlan plan;
  StreetNetwork streets;
  std::vector<StripField> fields;
};
auto Get(const uint64_t seed) -> const Farmland & {
  static std::map<uint64_t, Farmland> places;
  const auto [entry, isNew] = places.try_emplace(seed);
  if (isNew) {
    auto &place = entry->second;
    place.plan = GenerateLandPlan({.seed = seed});
    place.streets = GenerateStreets(place.plan, {.seed = seed});
    place.fields = LayFields(place.plan, place.streets, {.seed = seed});
  }
  return entry->second;
}
auto Turned(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> float {
  return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}
/// How far apart two convex shapes are along the sides of the first, less than nought where none of
/// these parts them.
auto GapAlongSides(const auto &shape, const auto &other) -> float {
  auto gap = std::numeric_limits<float>::lowest();
  for (size_t i = 0; i < shape.size(); ++i) {
    const auto &a = shape[i];
    const auto &b = shape[(i + 1) % shape.size()];
    auto nearest = std::numeric_limits<float>::max();
    for (const auto &p : other)
      nearest = std::min(nearest, -Turned(a, b, p) / glm::distance(a, b));
    gap = std::max(gap, nearest);
  }
  return gap;
}
/// How near a line comes to a field, looked at every metre along it.
auto DistanceTo(const std::array<glm::vec2, 4> &field, const std::array<glm::vec2, 2> &line) -> float {
  auto nearest = std::numeric_limits<float>::max();
  const auto steps = static_cast<int>(glm::distance(line[0], line[1])) + 1;
  for (auto k = 0; k <= steps; ++k) {
    const auto p = glm::mix(line[0], line[1], static_cast<float>(k) / static_cast<float>(steps));
    auto isInside = true;
    for (size_t i = 0; i < field.size(); ++i) {
      const auto &a = field[i];
      const auto along = field[(i + 1) % field.size()] - a;
      isInside = isInside && Turned(a, a + along, p) > .0f;
      nearest = std::min(nearest, glm::distance(p, a + along * std::clamp(glm::dot(p - a, along) / glm::dot(along, along), .0f, 1.f)));
    }
    if (isInside)
      return .0f;
  }
  return nearest;
}
/// What is in each square of the map, as everything against everything else is too much.
class Squares {
public:
  auto Visit(const auto &points, const float margin, auto &&visit) -> void {
    auto low = points.front();
    auto high = low;
    for (const auto &p : points) {
      low = glm::min(low, p);
      high = glm::max(high, p);
    }
    const auto from = glm::ivec2(glm::floor((low - margin) / SIZE));
    const auto to = glm::ivec2(glm::floor((high + margin) / SIZE));
    for (auto y = from.y; y <= to.y; ++y)
      for (auto x = from.x; x <= to.x; ++x)
        visit(squares[{x, y}]);
  }
private:
  static constexpr float SIZE = 64.f;
  std::map<std::pair<int, int>, std::vector<uint32_t>> squares;
};
} // namespace
TEST(StripFields, CoverMostOfTheCountryAndNothingElse) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, fields] = Get(seed);
    auto country = .0f;
    for (const auto &district : plan.GetDistricts())
      country += district.use == LandUse::Country ? district.area : .0f;
    auto farmed = .0f;
    auto strayed = 0;
    for (const auto &field : fields) {
      farmed += field.area;
      const auto middle = (field.corners[0] + field.corners[1] + field.corners[2] + field.corners[3]) * .25f;
      EXPECT_EQ(plan.UseAt(middle), LandUse::Country) << "seed " << seed << " at " << middle.x << ", " << middle.y;
      for (const auto &corner : field.corners)
        strayed += plan.UseAt(glm::mix(corner, middle, .02f)) != LandUse::Country;
    }
    EXPECT_GT(farmed, .7f * country) << "seed " << seed;
    EXPECT_LT(strayed, static_cast<int>(fields.size()) / 50) << "seed " << seed;
  }
}
TEST(StripFields, ReachTheEdgesOfTheMap) {
  // A stretch of country along an edge whose ring of streets was not closed has no field at all.
  constexpr auto STRETCH = 400.f;
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, fields] = Get(seed);
    const auto size = glm::vec2(plan.GetTiles()) * plan.GetTileSize();
    for (auto side = 0; side < 4; ++side)
      for (auto start = .0f; start + STRETCH <= size.x; start += STRETCH * .5f) {
        const auto PlaceOf = [&](const float along, const float in) {
          const auto far = side % 2 == 0 ? in : size.x - in;
          return side < 2 ? glm::vec2(along, far) : glm::vec2(far, along);
        };
        auto isOpen = true;
        for (auto along = .0f; along <= STRETCH; along += 10.f)
          for (auto in = 1.f; in < 100.f; in += 10.f)
            isOpen = isOpen && plan.UseAt(PlaceOf(start + along, in)) == LandUse::Country;
        if (!isOpen)
          continue;
        const auto low = glm::min(PlaceOf(start, .0f), PlaceOf(start + STRETCH, 100.f));
        const auto high = glm::max(PlaceOf(start, .0f), PlaceOf(start + STRETCH, 100.f));
        EXPECT_TRUE(std::ranges::any_of(fields, [&](const StripField &field) { return glm::all(glm::greaterThan(field.corners[0], low)) && glm::all(glm::lessThan(field.corners[0], high)); })) << "seed " << seed << ", side " << side << " from " << start;
      }
  }
}
TEST(StripFields, AreLongAndNarrow) {
  const FieldSettings settings;
  for (uint64_t seed = 0; seed < TOWNS; ++seed)
    for (const auto &field : Get(seed).fields) {
      const auto &[a, b, c, d] = field.corners;
      // Counter-clockwise, and no corner turned in.
      for (size_t i = 0; i < 4; ++i)
        EXPECT_GT(Turned(field.corners[i], field.corners[(i + 1) % 4], field.corners[(i + 2) % 4]), .0f);
      const auto way = glm::normalize(b - a);
      const auto width = Turned(a, b, d) / glm::distance(a, b);
      EXPECT_NEAR(glm::dot(way, glm::normalize(c - d)), 1.f, 1e-3f);
      EXPECT_LT(width, settings.maxWidth * 1.6f);
      EXPECT_GE((glm::distance(a, b) + glm::distance(c, d)) * .5f, settings.minLength * .99f);
      EXPECT_NEAR(field.area, (glm::distance(a, b) + glm::distance(c, d)) * .5f * width, field.area * .01f);
    }
}
TEST(StripFields, LieBetweenTheStreets) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, fields] = Get(seed);
    Squares squares;
    for (uint32_t i = 0; i < fields.size(); ++i)
      squares.Visit(fields[i].corners, .0f, [&](auto &square) { square.push_back(i); });
    for (uint32_t i = 0; i < streets.GetLinks().size(); ++i) {
      const auto shape = streets.GetShape(i);
      const auto half = streets.GetLinks()[i].width * .5f;
      for (size_t k = 1; k < shape.size(); ++k) {
        const std::array ends{shape[k - 1], shape[k]};
        squares.Visit(ends, half, [&](auto &square) {
          for (const auto field : square)
            EXPECT_GT(DistanceTo(fields[field].corners, ends), half - .01f) << "seed " << seed << " at " << shape[k].x << ", " << shape[k].y;
        });
      }
    }
  }
}
TEST(StripFields, DoNotOverlap) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &fields = Get(seed).fields;
    Squares squares;
    for (uint32_t i = 0; i < fields.size(); ++i)
      squares.Visit(fields[i].corners, .0f, [&](auto &square) {
        for (const auto other : square)
          EXPECT_GT(std::max(GapAlongSides(fields[i].corners, fields[other].corners), GapAlongSides(fields[other].corners, fields[i].corners)), .0f) << "seed " << seed << " at " << fields[i].corners[0].x << ", " << fields[i].corners[0].y;
        square.push_back(i);
      });
  }
}
TEST(StripFields, AreTheSameEveryTime) {
  const auto &[plan, streets, fields] = Get(2);
  const auto again = LayFields(plan, streets, {.seed = 2});
  ASSERT_EQ(again.size(), fields.size());
  std::set<uint64_t> keys;
  for (size_t i = 0; i < again.size(); ++i) {
    ASSERT_EQ(again[i].corners, fields[i].corners);
    keys.insert(again[i].key);
  }
  EXPECT_EQ(keys.size(), fields.size());
  EXPECT_TRUE(LayFields({}, {}, {}).empty());
}
