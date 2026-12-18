#pragma once
#include <application.hpp>
#include <application_description.hpp>
#include <array>
#include <command_line.hpp>
#include <concepts.hpp>
#include <cstdlib>
#include <frame_budget.hpp>
#include <gpu_archetype.hpp>
#include <macros.hpp>
#include <profiler.hpp>
#include <rendering_system.hpp>
#include <span>
#include <spdlog/spdlog.h>
#include <system.hpp>
#include <tuple>
#include <type_list.hpp>
#include <type_traits>
#include <utility>
#include <world.hpp>
namespace kuki {
/// @brief A system's `CPU_SHARE`, refusing one that does not declare it.
template <typename T>
constexpr auto CpuShareOf() -> float {
  static_assert(HasCpuShare<T>, "a system has no CPU_SHARE -- declare `static constexpr float CPU_SHARE`, the milliseconds of FRAME_BUDGET_MS its Tick, Update and LateUpdate take at one tick a frame");
  if constexpr (HasCpuShare<T>)
    return static_cast<float>(T::CPU_SHARE);
  else
    return .0f;
}
/// @brief Whether a system moves a GPU archetype of a world's, or none at all.
template <typename W, typename T>
constexpr auto MovesOneOf() -> bool {
  if constexpr (IsKernelSystem<T>)
    return Contains<typename W::GpuArchetypes, typename T::Moves>;
  else
    return true;
}
/// @brief Whether a system is the one that moves a GPU archetype.
template <typename A, typename T>
constexpr auto IsMovedBy() -> bool {
  if constexpr (IsKernelSystem<T>)
    return std::is_same_v<typename T::Moves, A>;
  else
    return false;
}
/// @brief Whether each of a list of GPU archetypes is moved by one of the systems.
template <typename List, typename... Systems>
inline constexpr bool AreMovedBy = true;
template <typename A, typename... As, typename... Systems>
inline constexpr bool AreMovedBy<TypeList<A, As...>, Systems...> = (IsMovedBy<A, Systems>() || ...) && AreMovedBy<TypeList<As...>, Systems...>;
/// @brief An application made of a world and a list of systems, both fixed at compile time.
///
/// `W` is the game's `World`: the archetypes the scene is given, and so everything its entities
/// can be made of. `EngineWorld` for an application that adds none.
///
/// The systems run in the order listed, in each phase: every `Start`, then the application's own
/// `Start` (where a game builds its scene), then every `PostStart`; each tick every `Tick`; each
/// frame every `Update`, every `LateUpdate`, and the drawing. Every `Shutdown` runs in the reverse
/// order, so a system is stopped before those listed ahead of it, which it may use, are.
///
/// Each system declares its share of the frame's CPU (`CPU_SHARE`), and the shares and the
/// engine's own (`ENGINE_CPU_SHARE`) may not add up to more than `FRAME_BUDGET_MS`. Each runs in a
/// profile scope named for it, so a frame that goes over can say which system it was.
template <IsWorld W, IsSystem... Systems>
class SystemApplication : public Application {
public:
  using WorldType = W;
  /// @brief Every command-line flag the application reads: the engine's, and those of each system
  /// that declares any. See `Flag`.
  static constexpr auto FLAGS = JoinFlags(ENGINE_FLAGS, FlagsOf<Systems>()...);
  static_assert(HasDistinctNames(FLAGS), "two of this application's systems, or a system and the engine, read a command-line flag of the same name -- see each system's FLAGS");
  /// @brief The CPU the frame is promised to take besides waiting: the engine's share and every
  /// system's.
  static constexpr float CPU_SHARE_TOTAL = (ENGINE_CPU_SHARE + ... + CpuShareOf<Systems>());
  static_assert(CPU_SHARE_TOTAL <= FRAME_BUDGET_MS, "this application's systems' CPU_SHAREs and ENGINE_CPU_SHARE add up to more than FRAME_BUDGET_MS -- take the time from another system's share, or make the system cheaper");
  static_assert((MovesOneOf<W, Systems>() && ...), "a system moves a GPU archetype this application's world does not declare -- add the system's Moves to the world");
  static_assert(AreMovedBy<typename W::GpuArchetypes, Systems...>, "this application's world declares a GPU archetype and no system that moves it -- list the system whose Moves it is");
  explicit SystemApplication(ApplicationDescription desc)
    : Application(std::move(desc)), systemsTuple(Systems(*this)...), systems{&std::get<Systems>(systemsTuple)...} {
    SetArchetypes(W::Specs());
    CheckArguments();
  }
  template <IsSystem T>
  auto GetSystem(this auto &self) -> decltype(auto) {
    return &std::get<T>(self.systemsTuple);
  }
protected:
  auto GetRenderingSystem() -> RenderingSystem * override {
    static_assert((std::is_same_v<Systems, RenderingSystem> || ...), "SystemApplication<...> must include RenderingSystem -- Application's own startup/render-pass logic depends on it existing");
    return &std::get<RenderingSystem>(systemsTuple);
  }
  auto StartSystems() -> void override {
    for (auto *system : systems)
      system->Start();
  }
  auto PostStartSystems() -> void override {
    for (auto *system : systems)
      system->PostStart();
  }
  /// @brief Every system's `Update`, then every `LateUpdate`, then the drawing.
  ///
  /// Drawing is `RenderingSystem::Update`, and it is held back to the end wherever the system stands
  /// in the list, so that a late update is never too late to be seen. The list puts it last anyway.
  /// The settings menu comes just before it, so that it is laid over everything the systems drew.
  auto UpdateSystems(const float deltaTime) -> void override {
    for (size_t i = 0; i < systems.size(); ++i)
      if (i != RENDERING_INDEX) {
        KUKI_PROFILE_SCOPE(SHARES[i].name);
        systems[i]->Update(deltaTime);
      }
    for (size_t i = 0; i < systems.size(); ++i) {
      KUKI_PROFILE_SCOPE(SHARES[i].name);
      systems[i]->LateUpdate(deltaTime);
    }
    UpdateSettingsMenu(deltaTime);
    KUKI_PROFILE_SCOPE(SHARES[RENDERING_INDEX].name);
    systems[RENDERING_INDEX]->Update(deltaTime);
  }
  auto TickSystems() -> void override {
    for (size_t i = 0; i < systems.size(); ++i) {
      KUKI_PROFILE_SCOPE(SHARES[i].name);
      systems[i]->Tick();
    }
  }
  auto GetSystemShares() const -> std::span<const SystemShare> override {
    return SHARES;
  }
  /// @brief Every system's `Shutdown`, last listed first: a system may use those listed before it
  /// (a game's system ends `NetworkSystem`'s session as it stops), and they are still running then.
  auto ShutdownSystems() -> void override {
    for (auto system = systems.rbegin(); system != systems.rend(); ++system)
      (*system)->Shutdown();
  }
private:
  /// @brief Where `RenderingSystem` stands in the list, past the end if it is missing (which
  /// `GetRenderingSystem` refuses).
  static constexpr size_t RENDERING_INDEX = [] {
    constexpr std::array<bool, sizeof...(Systems)> isRendering{std::is_same_v<Systems, RenderingSystem>...};
    size_t index = 0;
    while (index < isRendering.size() && !isRendering[index])
      ++index;
    return index;
  }();
  static constexpr std::array<SystemShare, sizeof...(Systems)> SHARES{SystemShare{TypeName<Systems>(), CpuShareOf<Systems>()}...};
  std::tuple<Systems...> systemsTuple;
  /// @brief Answers `--help`, and says which arguments nothing in the application reads.
  ///
  /// A warning and not a refusal: an argument nothing reads is almost always a typo, and a run that
  /// stopped over one would be harder to script than one that says so and carries on.
  static auto CheckArguments() -> void {
    const auto arguments = GetCommandLineArguments();
    if (HasFlag(arguments, HELP_FLAG)) {
      spdlog::info("Flags:\n{}", DescribeFlags(FLAGS));
      std::exit(0);
    }
    for (const auto &unknown : FindUnknownFlags(arguments, FLAGS))
      spdlog::warn("[Application] Nothing reads the flag {}; --help lists those that something does", unknown);
  }
  std::array<System *, sizeof...(Systems)> systems;
};
} // namespace kuki
