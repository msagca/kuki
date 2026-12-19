#pragma once
#ifdef KUKI_HAS_DIRECTX
#include <cstddef>
#include <cstdint>
#include <dx_common.hpp>
#include <dx_pipeline.hpp>
#include <gpu_entities.hpp>
#include <kuki_engine_export.h>
#include <span>
#include <vector>
namespace kuki {
/// @brief The entities of one `GpuTable` in video memory, where all there is of them lives.
///
/// Every buffer is as large as the table may ever be, so nothing is copied to a larger one. None is
/// kept in a state between frames: a buffer decays to `COMMON` at the end of the command list that
/// used it and is promoted by its next use.
struct DXKernelBuffers {
  ComPtr<ID3D12Resource> rows;
  ComPtr<ID3D12Resource> matrices;
  ComPtr<ID3D12Resource> tints;
  ComPtr<ID3D12Resource> cells;
  /// @brief What never changes of the table (`GpuTable::ground`), put here by whoever uploads it.
  ComPtr<ID3D12Resource> ground;
  /// @brief `GpuTable::routes`, if the table has any, put here before the ground is: once the ground is
  /// there, so are they.
  ComPtr<ID3D12Resource> routes;
  /// @brief What a row is written to on its way to `rows`, at the place it will have there, so that
  /// none is ever written twice and no frame in flight has to be waited for. Let go of by whoever
  /// holds the buffers once everyone there will ever be is in.
  ComPtr<ID3D12Resource> staging;
  std::byte *mapped{};
  /// @brief How many rows have been written to `staging`, copied to `rows`, and given a matrix.
  uint32_t staged{};
  uint32_t copied{};
  uint32_t placed{};
  uint32_t run{};
  /// @brief Whether the work queue is writing arrivals to `staging`.
  bool queued{};
};
/// @brief Makes the next buffer a table has not got yet, the ground and routes aside.
///
/// One at a time, so that a frame need not make all of them.
/// @return Whether there was one to make and it was made. False too once all are there.
KUKI_ENGINE_API auto MakeNextKernelBuffer(ID3D12Device *, const GpuTable &, DXKernelBuffers &) -> bool;
/// @brief Whether a table has every buffer its kernel needs, the ground among them.
KUKI_ENGINE_API auto HasAllKernelBuffers(const DXKernelBuffers &) -> bool;
/// @brief Writes as many of a table's arrivals to the staging buffer as `bytes` holds.
/// @return Whether any wait still.
KUKI_ENGINE_API auto StageKernelRows(GpuTable &, DXKernelBuffers &, const size_t bytes) -> bool;
/// @brief The pipelines of a kernel's stages, in order, or nothing until all are made.
///
/// All are asked for at once, or they would arrive a frame apart.
KUKI_ENGINE_API auto FindKernelPipelines(DXPipelineCache &, ID3D12Device *, const GpuKernel &, std::vector<const DXPipeline *> &) -> bool;
/// @brief Records the copy of the rows staged since the last time to where the kernel moves them.
///
/// For every table before any kernel is recorded, as a kernel may read another's rows, which then cannot
/// be copied to in the same list.
KUKI_ENGINE_API auto RecordKernelArrivals(ID3D12GraphicsCommandList *, DXKernelBuffers &, const GpuTable &) -> void;
/// @brief Records a table's kernel: the rows staged copied in, and every stage run over all of them.
///
/// @param seen The buffers of the table it sees (`GpuTable::sees`), if that is there.
///
/// Leaves the matrices and tints to be read by a vertex or a compute shader, and the time to move by
/// spent. Nothing is recorded with nobody new and no time to move by.
KUKI_ENGINE_API auto RecordKernel(ID3D12GraphicsCommandList *, std::span<const DXPipeline *const>, DXKernelBuffers &, GpuTable &, const DXKernelBuffers *seen = nullptr) -> void;
} // namespace kuki
#endif
