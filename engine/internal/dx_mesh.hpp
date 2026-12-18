#pragma once
#ifdef KUKI_HAS_DIRECTX
#include <bounding_box.hpp>
#include <buffer_object.hpp>
#include <dx_common.hpp>
#include <vector>
namespace kuki {
/// @brief Vertex and index buffers for one mesh, with the views the input assembler binds.
///
/// Both buffers live in an upload heap so the data can be written once with `Map` and needs no
/// staging copy or barrier. That costs bandwidth on every draw versus a default-heap resource, so
/// static geometry should eventually move.
///
/// TODO: stage through an upload heap into a default heap once meshes are large enough to matter
struct DXMesh final : public BufferObject {
  ComPtr<ID3D12Resource> vertexBuffer;
  ComPtr<ID3D12Resource> indexBuffer;
  D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
  D3D12_INDEX_BUFFER_VIEW indexBufferView{};
  uint32_t vertexCount{};
  uint32_t indexCount{};
  /// @brief How many of its indices, or vertices if it has none, a shadow is drawn from: those of the
  /// triangles that cast one (`MeshAsset::casting`).
  uint32_t castingCount{};
  /// @brief Whether the mesh is posed by a bone palette rather than by its entity's transform.
  ///
  /// A skinned mesh needs a different pipeline, a different vertex layout and a per-draw bone
  /// buffer, so it cannot share a batch with a static one even when the geometry is identical.
  bool skinned{};
  /// @brief For a skinned mesh, how far each bone reaches (`MeasureBoneReach`), which a figure is
  /// culled by. Empty where some vertex is moved by no bone, and the mesh is then never culled.
  std::vector<float> boneReach;
  /// @brief Which upload made this copy, counted over every mesh, so that what was worked out from one
  /// is told from what another, uploaded into the same place, needs worked out again. Nought for none.
  uint64_t copy{};
  /// @brief The box round its vertices in its own space, for a probe field to place it by: empty until
  /// one is traced (`DXRenderer::MeasureMesh`). Not the asset's bounds, which are the game's to give
  /// and may be left out.
  BoundingBox box{};
  /// @brief The `MeshAsset::revision` this copy was uploaded from.
  uint32_t revision{};
  /// @brief Whether it has been uploaded, if only to find there is nothing in it.
  bool made{};
  /// @brief Which job of the work queue is uploading it, nought for none. A number, so that a job
  /// left over from a mesh since removed does not take one made under the same id for its own.
  uint64_t upload{};
  /// @brief How many indices, or vertices if it has none, a pass draws: the camera's all of them, a
  /// shadow's those that cast.
  auto DrawCount(const bool camera) const -> uint32_t {
    return !camera ? castingCount : indexCount > 0 ? indexCount
                                                   : vertexCount;
  }
  explicit operator bool() const {
    return vertexBuffer && vertexCount > 0;
  }
};
} // namespace kuki
#endif
