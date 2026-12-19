#ifdef KUKI_HAS_DIRECTX
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dx_common.hpp>
#include <dx_kernel.hpp>
#include <dx_pipeline.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float4.hpp>
#include <gpu_archetype.hpp>
#include <gpu_entities.hpp>
#include <kernel_limits.hpp>
#include <span>
#include <string>
#include <vector>
namespace kuki {
auto MakeNextKernelBuffer(ID3D12Device *device, const GpuTable &table, DXKernelBuffers &buffers) -> bool {
  if (!device || !table.kernel)
    return false;
  const auto Make = [&](ComPtr<ID3D12Resource> &buffer, const uint64_t bytes, const char *what) {
    const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(std::max<uint64_t>(bytes, sizeof(uint32_t)), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    return !DXFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&buffer)), what);
  };
  const auto rows = static_cast<uint64_t>(table.capacity);
  if (!buffers.rows)
    return Make(buffers.rows, rows * table.rowBytes, "CreateCommittedResource for a kernel's rows");
  if (!buffers.matrices)
    return Make(buffers.matrices, rows * sizeof(glm::mat4), "CreateCommittedResource for a kernel's matrices");
  if (!buffers.tints)
    return Make(buffers.tints, rows * sizeof(glm::vec4), "CreateCommittedResource for a kernel's tints");
  if (!buffers.cells)
    return Make(buffers.cells, static_cast<uint64_t>(table.cells) * table.kernel->cellWords * sizeof(uint32_t), "CreateCommittedResource for a kernel's cells");
  if (buffers.mapped || buffers.staged == table.capacity)
    return false;
  const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_UPLOAD);
  const auto desc = CD3DX12_RESOURCE_DESC::Buffer(rows * table.rowBytes);
  if (DXFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffers.staging)), "CreateCommittedResource for a kernel's arrivals"))
    return false;
  void *mapped{};
  const CD3DX12_RANGE none(0, 0);
  if (DXFailed(buffers.staging->Map(0, &none, &mapped), "Map a kernel's arrivals")) {
    buffers.staging.Reset();
    return false;
  }
  buffers.mapped = static_cast<std::byte *>(mapped);
  return true;
}
auto HasAllKernelBuffers(const DXKernelBuffers &buffers) -> bool {
  return buffers.rows && buffers.matrices && buffers.tints && buffers.cells && buffers.ground;
}
auto StageKernelRows(GpuTable &table, DXKernelBuffers &buffers, const size_t bytes) -> bool {
  if (!buffers.mapped)
    return false;
  const auto size = static_cast<size_t>(table.capacity) * table.rowBytes;
  const auto at = static_cast<size_t>(buffers.staged) * table.rowBytes;
  buffers.staged += table.Send({buffers.mapped + at, std::min(bytes, size - at)});
  return table.sent < table.count;
}
auto FindKernelPipelines(DXPipelineCache &cache, ID3D12Device *device, const GpuKernel &kernel, std::vector<const DXPipeline *> &found) -> bool {
  found.clear();
  auto ready = true;
  const std::string file(kernel.file);
  for (const auto &stage : kernel.stages) {
    const auto *pipeline = cache.GetKernelPipeline(device, file, std::string(stage.entryPoint));
    ready &= pipeline && *pipeline;
    found.push_back(pipeline);
  }
  return ready;
}
auto RecordKernelArrivals(ID3D12GraphicsCommandList *commandList, DXKernelBuffers &buffers, const GpuTable &table) -> void {
  const auto arrived = buffers.staged - buffers.copied;
  if (!commandList || !HasAllKernelBuffers(buffers) || arrived == 0)
    return;
  const auto at = static_cast<uint64_t>(buffers.copied) * table.rowBytes;
  commandList->CopyBufferRegion(buffers.rows.Get(), at, buffers.staging.Get(), at, static_cast<uint64_t>(arrived) * table.rowBytes);
  const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(buffers.rows.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  commandList->ResourceBarrier(1, &barrier);
  buffers.copied = buffers.staged;
}
auto RecordKernel(ID3D12GraphicsCommandList *commandList, const std::span<const DXPipeline *const> pipelines, DXKernelBuffers &buffers, GpuTable &table, const DXKernelBuffers *seen) -> void {
  if (!commandList || pipelines.empty() || !HasAllKernelBuffers(buffers))
    return;
  RecordKernelArrivals(commandList, buffers, table);
  if (buffers.copied == 0 || (buffers.copied == buffers.placed && table.step <= .0f))
    return;
  // Not before its own kernel has run: until then its cells hold nothing anybody wrote.
  const auto sees = seen && HasAllKernelBuffers(*seen) && seen->run > 0;
  if (sees) {
    const auto settled = CD3DX12_RESOURCE_BARRIER::UAV(nullptr);
    commandList->ResourceBarrier(1, &settled);
  }
  // `Kernel` in kernel.hlsli.
  const struct {
    uint32_t count;
    uint32_t cells;
    float step;
    uint32_t run;
    uint32_t sees;
  } constants{buffers.copied, table.cells, table.step, buffers.run++, sees ? 1u : 0u};
  commandList->SetComputeRootSignature(pipelines.front()->rootSignature.Get());
  commandList->SetComputeRoot32BitConstants(0, sizeof(constants) / sizeof(uint32_t), &constants, 0);
  commandList->SetComputeRoot32BitConstants(1, MAX_KERNEL_SETTINGS / sizeof(uint32_t), table.settings.data(), 0);
  commandList->SetComputeRootShaderResourceView(2, buffers.ground->GetGPUVirtualAddress());
  commandList->SetComputeRootUnorderedAccessView(3, buffers.rows->GetGPUVirtualAddress());
  commandList->SetComputeRootUnorderedAccessView(4, buffers.matrices->GetGPUVirtualAddress());
  commandList->SetComputeRootUnorderedAccessView(5, buffers.tints->GetGPUVirtualAddress());
  commandList->SetComputeRootUnorderedAccessView(6, buffers.cells->GetGPUVirtualAddress());
  // A table without routes reads none, but something has to be bound.
  commandList->SetComputeRootShaderResourceView(7, (buffers.routes ? buffers.routes : buffers.ground)->GetGPUVirtualAddress());
  // Nor does one that sees nobody read these.
  commandList->SetComputeRootUnorderedAccessView(8, (sees ? seen->cells : buffers.cells)->GetGPUVirtualAddress());
  commandList->SetComputeRootUnorderedAccessView(9, (sees ? seen->rows : buffers.rows)->GetGPUVirtualAddress());
  for (size_t stage = 0; stage < pipelines.size(); ++stage) {
    if (stage > 0) {
      const auto written = CD3DX12_RESOURCE_BARRIER::UAV(nullptr);
      commandList->ResourceBarrier(1, &written);
    }
    const auto over = table.kernel->stages[stage].span == KernelSpan::Cells ? table.cells : buffers.copied;
    commandList->SetPipelineState(pipelines[stage]->pipelineState.Get());
    commandList->Dispatch((over + KERNEL_GROUP_SIZE - 1) / KERNEL_GROUP_SIZE, 1, 1);
  }
  const D3D12_RESOURCE_BARRIER toRead[]{
    CD3DX12_RESOURCE_BARRIER::Transition(buffers.matrices.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
    CD3DX12_RESOURCE_BARRIER::Transition(buffers.tints.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
  };
  commandList->ResourceBarrier(2, toRead);
  buffers.placed = buffers.copied;
  table.step = .0f;
}
} // namespace kuki
#endif
