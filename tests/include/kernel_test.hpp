#pragma once
#ifdef KUKI_HAS_DIRECTX
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <dx_common.hpp>
#include <dx_kernel.hpp>
#include <dx_pipeline.hpp>
#include <gpu_archetype.hpp>
#include <gpu_entities.hpp>
#include <gtest/gtest.h>
#include <span>
#include <thread>
#include <utility>
#include <vector>
/// A kernel recorded as the renderer records it, with no window: run by the graphics card, or where there
/// is none, as on CI's machines, by Windows' software adapter.
class KernelTest : public testing::Test {
protected:
  virtual auto Kernel() const -> const kuki::GpuKernel & = 0;
  void SetUp() override {
    kuki::ComPtr<IDXGIFactory6> factory;
    ASSERT_TRUE(SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))));
    if (kuki::ComPtr<IDXGIAdapter1> card; !kuki::SelectDXDevice(factory.Get(), card, device)) {
      kuki::ComPtr<IDXGIAdapter> software;
      ASSERT_TRUE(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&software))));
      ASSERT_TRUE(SUCCEEDED(D3D12CreateDevice(software.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))));
      // Windows 10's says it has model 6.0, and then crashes making the simplest pipeline of it.
      if (kuki::QueryDXCapabilities(device.Get()).shaderModel <= D3D_SHADER_MODEL_6_0)
        GTEST_SKIP() << "no graphics card, and a software adapter too old to run the engine's shaders";
    }
    const D3D12_COMMAND_QUEUE_DESC desc{.Type = D3D12_COMMAND_LIST_TYPE_DIRECT};
    ASSERT_TRUE(SUCCEEDED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue))));
    ASSERT_TRUE(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))));
    ASSERT_TRUE(SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&commandList))));
    ASSERT_TRUE(SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))));
    Find(Kernel(), pipelines);
  }
  auto Find(const kuki::GpuKernel &kernel, std::vector<const kuki::DXPipeline *> &found) -> void {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!kuki::FindKernelPipelines(cache, device.Get(), kernel, found)) {
      ASSERT_LT(std::chrono::steady_clock::now(), until) << "the kernel's pipelines were never made";
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
  auto MakeBuffer(const D3D12_HEAP_TYPE type, const uint64_t bytes) -> kuki::ComPtr<ID3D12Resource> {
    const CD3DX12_HEAP_PROPERTIES heap(type);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
    kuki::ComPtr<ID3D12Resource> buffer;
    EXPECT_TRUE(SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer))));
    return buffer;
  }
  /// Opens a table and sends everyone in it, which the renderer spreads over frames.
  template <typename Row>
  auto Fill(kuki::GpuTable opened, const std::vector<Row> &rows) -> void {
    Fill(std::move(opened), rows, buffers, table);
  }
  /// The same for one beside the fixture's own, to be run by whoever opens it.
  template <typename Row>
  auto Fill(kuki::GpuTable opened, const std::vector<Row> &rows, kuki::DXKernelBuffers &buffers, kuki::GpuTable *&table) -> void {
    const auto key = opened.key;
    table = &entities.Open(std::move(opened));
    for (const auto &row : rows)
      ASSERT_TRUE(entities.Create(key, std::as_bytes(std::span(&row, 1))));
    buffers = {};
    while (kuki::MakeNextKernelBuffer(device.Get(), *table, buffers)) {
    }
    const auto Upload = [&](const auto &values) {
      const auto bytes = values.size() * sizeof(values[0]);
      auto buffer = MakeBuffer(D3D12_HEAP_TYPE_UPLOAD, bytes);
      void *mapped{};
      EXPECT_TRUE(SUCCEEDED(buffer->Map(0, nullptr, &mapped)));
      memcpy(mapped, values.data(), bytes);
      buffer->Unmap(0, nullptr);
      return buffer;
    };
    if (!table->routes.empty())
      buffers.routes = Upload(table->routes);
    buffers.ground = Upload(table->ground);
    ASSERT_TRUE(kuki::HasAllKernelBuffers(buffers));
    while (kuki::StageKernelRows(*table, buffers, 1000)) {
    }
  }
  auto Submit() -> void {
    ASSERT_TRUE(SUCCEEDED(commandList->Close()));
    ID3D12CommandList *lists[]{commandList.Get()};
    queue->ExecuteCommandLists(1, lists);
    ASSERT_TRUE(SUCCEEDED(queue->Signal(fence.Get(), ++submitted)));
    // Without an event the call returns once the fence is reached.
    ASSERT_TRUE(SUCCEEDED(fence->SetEventOnCompletion(submitted, nullptr)));
    ASSERT_TRUE(SUCCEEDED(allocator->Reset()));
    ASSERT_TRUE(SUCCEEDED(commandList->Reset(allocator.Get(), nullptr)));
    ASSERT_TRUE(SUCCEEDED(device->GetDeviceRemovedReason()));
  }
  auto Run() -> void {
    kuki::RecordKernel(commandList.Get(), pipelines, buffers, *table);
    Submit();
  }
  template <typename T>
  auto Read(const kuki::ComPtr<ID3D12Resource> &buffer) -> std::vector<T> {
    return Read<T>(buffer, buffers.placed);
  }
  template <typename T>
  auto Read(const kuki::ComPtr<ID3D12Resource> &buffer, const size_t count) -> std::vector<T> {
    std::vector<T> read(count);
    const auto bytes = read.size() * sizeof(T);
    const auto readback = MakeBuffer(D3D12_HEAP_TYPE_READBACK, bytes);
    commandList->CopyBufferRegion(readback.Get(), 0, buffer.Get(), 0, bytes);
    Submit();
    void *mapped{};
    EXPECT_TRUE(SUCCEEDED(readback->Map(0, nullptr, &mapped)));
    memcpy(read.data(), mapped, bytes);
    readback->Unmap(0, nullptr);
    return read;
  }
  kuki::ComPtr<ID3D12Device> device;
  kuki::ComPtr<ID3D12CommandQueue> queue;
  kuki::ComPtr<ID3D12CommandAllocator> allocator;
  kuki::ComPtr<ID3D12GraphicsCommandList> commandList;
  kuki::ComPtr<ID3D12Fence> fence;
  uint64_t submitted{};
  kuki::DXPipelineCache cache;
  std::vector<const kuki::DXPipeline *> pipelines;
  kuki::DXKernelBuffers buffers;
  kuki::GpuEntities entities;
  kuki::GpuTable *table{};
};
#endif
