#pragma once
#include <archetype.hpp>
#include <concepts>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
namespace kuki {
/// @brief What one stage of a kernel is run over: every entity, or every cell of the space it sorts
/// them into to find who is near whom.
enum class KernelSpan : uint8_t {
  Entities,
  Cells
};
/// @brief One stage of a kernel: a compute entry point, and what it is run once for.
struct KernelStage {
  std::string_view entryPoint;
  KernelSpan span{KernelSpan::Entities};
};
/// @brief The compute shader that moves the entities of a GPU archetype, its stages run in order, each
/// seeing what the one before it wrote.
///
/// Every kernel is given the same things, declared in `kernel.hlsli`: the entities' rows, the ground
/// they move over, cells to sort them into, and the world matrices and tints it writes, which the
/// passes that draw read where they lie.
struct GpuKernel {
  /// @brief The shader file, without its extension.
  std::string_view file;
  std::span<const KernelStage> stages;
  /// @brief The words kept for each cell.
  uint32_t cellWords{};
};
/// @brief What a type needs to be the row of a GPU archetype: `KERNEL`, the `GpuKernel` that moves it.
template <typename T>
struct GpuRowTraits;
template <typename T>
concept IsGpuRow = requires {
  { GpuRowTraits<T>::KERNEL } -> std::convertible_to<const GpuKernel &>;
};
/// @brief An archetype whose entities live in video memory alone, moved by a compute kernel and drawn
/// from where it leaves them.
///
/// For what a game could want by the hundred thousand. Listed in a `World` beside the others, so where
/// its entities live is settled when the game is compiled. Nothing of one is kept on this side or read
/// back: `World::Create` sends a row and hands back no id, and asking for one or visiting them with a
/// query does not compile. What the game has to know of, or the rules decide by, is an entity of an
/// `Archetype`.
///
/// They need not come out the same on another run, or on another GPU.
template <typename Row>
struct GpuArchetype {
  using RowType = Row;
  static_assert(IsGpuRow<Row>, "a GPU archetype's row names no kernel -- specialize GpuRowTraits with the GpuKernel that moves it");
  static_assert(std::is_trivially_copyable_v<Row>, "a GPU archetype's row must be trivially copyable -- it is sent to the GPU as the bytes it is");
  static_assert(sizeof(Row) % 16 == 0, "a GPU archetype's row must be a whole number of float4s, as the shader reads it");
};
template <typename T>
inline constexpr bool IsGpuArchetypeType = false;
template <typename Row>
inline constexpr bool IsGpuArchetypeType<GpuArchetype<Row>> = true;
template <typename T>
concept IsGpuArchetype = IsGpuArchetypeType<T>;
/// @brief What a `World` lists: an archetype of either kind.
template <typename T>
concept IsWorldArchetype = IsArchetype<T> || IsGpuArchetype<T>;
/// @brief Whether a system is the one that tells a GPU archetype's kernel what to do, which it says
/// with `using Moves = ...`.
template <typename T>
concept IsKernelSystem = requires { typename T::Moves; } && IsGpuArchetype<typename T::Moves>;
} // namespace kuki
