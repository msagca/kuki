#pragma once
#include <concepts>
#include <source_location>
#include <string_view>
namespace kuki {
/// @brief What a frame may spend, in milliseconds, of the CPU and, separately, of the GPU: 60 fps on
/// the reference machine (RTX 3070, i5-3470) in a Release build.
///
/// The CPU's is split into shares that add up to no more than this, each held by what spends it: the
/// engine's own frame work (`ENGINE_CPU_SHARE`) and each system's (`CPU_SHARE`, summed by
/// `SystemApplication`). The GPU's is not split: a render pass may take what the frame has room for,
/// since how much one ought to take next to another is nothing a number fixed ahead can say.
/// Waiting on the OS, the driver or the display is outside the budget. `--budget-check` holds a run
/// to it, and compares what each pass took with an earlier run.
inline constexpr float FRAME_BUDGET_MS = 16.f;
/// @brief The CPU the engine's own frame work may take besides the systems: input, and the frame's
/// begin and present less their waits.
///
/// About a tenth of a millisecond a frame once a scene is loaded, but polling the window's events
/// now and then takes two or three. Loading is in no share: `WorkQueue` does it in what the rest of a
/// frame leaves.
inline constexpr float ENGINE_CPU_SHARE = 2.f;
/// @brief Whether a system says what share of the CPU budget its frame takes: its `Tick`, `Update`
/// and `LateUpdate` at one tick a frame, in milliseconds.
template <typename T>
concept HasCpuShare = requires {
  { T::CPU_SHARE } -> std::convertible_to<float>;
};
/// @brief A system's name and its `CPU_SHARE`, as `SystemApplication` lists them for
/// `--budget-check`.
struct SystemShare {
  std::string_view name;
  float cpu{};
};
/// @brief A type's name without its namespace, as the compiler spells it: what a system's profile
/// scope is called, and so how `--budget-check` names one that ran over.
///
/// Read out of `std::source_location`'s function name, which every compiler writes with the type
/// in it, rather than from `typeid`, which on GCC and Clang is mangled.
template <typename T>
constexpr auto TypeName() -> std::string_view {
  std::string_view name = std::source_location::current().function_name();
  // MSVC: `... TypeName<class kuki::RenderingSystem>(void)`. GCC and Clang: `... [T = kuki::RenderingSystem]`.
  if (const auto open = name.find("TypeName<"); open != std::string_view::npos) {
    name.remove_prefix(open + 9);
    name = name.substr(0, name.rfind(">("));
  } else if (const auto equals = name.rfind("T = "); equals != std::string_view::npos) {
    name.remove_prefix(equals + 4);
    name = name.substr(0, name.find_first_of(";]"));
  }
  for (const auto keyword : {std::string_view("class "), std::string_view("struct ")})
    if (name.starts_with(keyword))
      name.remove_prefix(keyword.size());
  if (const auto scope = name.rfind("::"); scope != std::string_view::npos)
    name.remove_prefix(scope + 2);
  return name;
}
} // namespace kuki
