#include <frame_budget.hpp>
#include <gtest/gtest.h>
#include <rendering_system.hpp>
#include <stress_system.hpp>
struct Unscoped {};
namespace outer::inner {
class Nested {};
} // namespace outer::inner
// A system's profile scope is its name, and `--budget-check` finds the scope by the name the
// application lists, so the two have to be the same short name on every compiler.
TEST(FrameBudget, TypeNameIsTheBareName) {
  EXPECT_EQ(kuki::TypeName<kuki::RenderingSystem>(), "RenderingSystem");
  EXPECT_EQ(kuki::TypeName<kuki::StressSystem>(), "StressSystem");
  EXPECT_EQ(kuki::TypeName<Unscoped>(), "Unscoped");
  EXPECT_EQ(kuki::TypeName<outer::inner::Nested>(), "Nested");
}
TEST(FrameBudget, EverySystemHasAShare) {
  EXPECT_TRUE(kuki::HasCpuShare<kuki::RenderingSystem>);
  EXPECT_FALSE(kuki::HasCpuShare<Unscoped>);
  EXPECT_LE(kuki::ENGINE_CPU_SHARE + kuki::RenderingSystem::CPU_SHARE, kuki::FRAME_BUDGET_MS);
}
