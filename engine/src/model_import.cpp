#include <algorithm>
#include <animator.hpp>
#include <assimp/GltfMaterial.h>
#include <assimp/color4.h>
#include <assimp/material.h>
#include <assimp/matrix4x4.h>
#include <assimp/mesh.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/types.h>
#include <bounding_box.hpp>
#include <cmath>
#include <color.hpp>
#include <filesystem>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/ext/vector_int4.hpp>
#include <glm/geometric.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <limits>
#include <model_asset.hpp>
#include <model_import.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <stb_image.h>
#include <string_view>
#include <texture.hpp>
#include <texture_content.hpp>
#include <unordered_map>
#include <utility>
namespace kuki {
// Declared here rather than in the header: their signatures name `aiMatrix4x4`, which cannot be
// forward declared, and they are only ever called from this file. The declarations carry the
// default arguments, since the definitions below do not repeat them.
auto AssimpToGlmMat4(const aiMatrix4x4 &) -> glm::mat4;
auto LoadMaterial(std::unordered_map<std::string, unsigned int> &, const aiMaterial &, ModelAsset &, const aiScene &, const std::filesystem::path & = {}) -> unsigned int;
auto LoadTextures(std::unordered_map<std::string, unsigned int> &, const aiMaterial &, const aiTextureType, ModelMaterial &, ModelAsset &, const aiScene &, const std::filesystem::path &) -> void;
/// @brief A `visited` entry for a map that was looked for and could not be read, so it is not
/// tried again for each material naming it. Distinct from an absent entry and from any index.
constexpr auto MISSING_TEXTURE = std::numeric_limits<unsigned int>::max();
auto TextureContentOf(const aiTextureType type) -> TextureContent {
  switch (type) {
  case aiTextureType_NORMALS:
    return TextureContent::Normal;
  case aiTextureType_METALNESS:
    return TextureContent::Metalness;
  case aiTextureType_AMBIENT_OCCLUSION:
    return TextureContent::Occlusion;
  case aiTextureType_DIFFUSE_ROUGHNESS:
    return TextureContent::Roughness;
  case aiTextureType_EMISSIVE:
    return TextureContent::Emissive;
  default:
    return TextureContent::Albedo;
  }
}
auto LoadMesh(const aiMesh &, ModelAsset &, BoundingBox &, unsigned int, const std::string & = {}) -> unsigned int;
auto AssimpToGlmMat4(const aiMatrix4x4 &m) -> glm::mat4 {
  return {m.a1, m.b1, m.c1, m.d1, m.a2, m.b2, m.c2, m.d2, m.a3, m.b3, m.c3, m.d3, m.a4, m.b4, m.c4, m.d4};
}
auto LoadMaterial(std::unordered_map<std::string, unsigned int> &visited, const aiMaterial &aiMaterial, ModelAsset &model, const aiScene &aiScene, const std::filesystem::path &path) -> unsigned int {
  const auto aiName = aiMaterial.GetName();
  const auto name = aiName.Empty() ? path.lexically_normal().string() : aiName.C_Str();
  if (auto it = visited.find(name); it != visited.end())
    return it->second;
  const unsigned int index = model.materials.size();
  visited.insert({name, index});
  model.materials.emplace_back();
  auto &material = model.materials.back();
  material.name = name;
  int shadingModel;
  if (aiMaterial.Get(AI_MATKEY_SHADING_MODEL, shadingModel) == AI_SUCCESS) {
    if (shadingModel == aiShadingMode_NoShading)
      material.type = MaterialType::Unlit;
    else
      material.type = MaterialType::Lit;
  }
  aiColor4D color;
  float value;
  if (aiMaterial.Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS)
    material.fallback.albedo = {color.r, color.g, color.b, color.a};
  if (aiMaterial.Get(AI_MATKEY_OPACITY, value) == AI_SUCCESS)
    material.fallback.albedo.w = value;
  if (aiString mode; aiMaterial.Get(AI_MATKEY_GLTF_ALPHAMODE, mode) == AI_SUCCESS) {
    const std::string_view name(mode.C_Str());
    if (name == "MASK")
      material.fallback.alphaMode = AlphaMode::Mask;
    else if (name == "BLEND")
      material.fallback.alphaMode = AlphaMode::Blend;
  } else if (material.fallback.albedo.w < 1.f)
    material.fallback.alphaMode = AlphaMode::Blend;
  if (aiMaterial.Get(AI_MATKEY_GLTF_ALPHACUTOFF, value) == AI_SUCCESS)
    material.fallback.alphaCutoff = value;
  if (aiMaterial.Get(AI_MATKEY_COLOR_EMISSIVE, color) == AI_SUCCESS)
    material.fallback.emissive = {color.r, color.g, color.b, color.a};
  if (aiMaterial.Get(AI_MATKEY_METALLIC_FACTOR, value) == AI_SUCCESS || aiMaterial.Get(AI_MATKEY_REFLECTIVITY, value) == AI_SUCCESS)
    material.fallback.metalness = value;
  if (aiMaterial.Get(AI_MATKEY_ROUGHNESS_FACTOR, value) == AI_SUCCESS)
    material.fallback.roughness = value;
  else if (aiMaterial.Get(AI_MATKEY_SHININESS, value) == AI_SUCCESS)
    material.fallback.roughness = std::sqrt(2.f / (value + 2.f));
  // The maps it names, each read once however many materials name it. `material` is not held
  // across these: reading a map does not add a material, but the reference is taken again to be sure.
  if (!path.empty())
    for (const auto type : {aiTextureType_DIFFUSE, aiTextureType_BASE_COLOR, aiTextureType_NORMALS, aiTextureType_METALNESS, aiTextureType_DIFFUSE_ROUGHNESS, aiTextureType_AMBIENT_OCCLUSION, aiTextureType_EMISSIVE})
      LoadTextures(visited, aiMaterial, type, model.materials[index], model, aiScene, path);
  return index;
}
auto LoadTextures(std::unordered_map<std::string, unsigned int> &visited, const aiMaterial &aiMaterial, const aiTextureType type, ModelMaterial &material, ModelAsset &model, const aiScene &aiScene, const std::filesystem::path &folder) -> void {
  const auto content = TextureContentOf(type);
  // glTF's base colour is reported both as diffuse and as base colour: one slot, read once.
  if (material.fallback.textureMask.test(static_cast<size_t>(content)))
    return;
  for (unsigned int i = 0; i < aiMaterial.GetTextureCount(type); ++i) {
    aiString recorded;
    if (aiMaterial.GetTexture(type, i, &recorded) != AI_SUCCESS || recorded.Empty())
      continue;
    const std::string name = recorded.C_Str();
    const auto *embedded = aiScene.GetEmbeddedTexture(recorded.C_Str());
    const auto resolved = embedded ? std::filesystem::path{} : ResolveTexturePath(folder, name);
    // Keyed on what the texels become as well as where they come from: one image bound as a colour
    // and as a mask is read twice, since it is compressed and filtered differently for each.
    const auto key = (embedded || resolved.empty() ? name : resolved.generic_string()) + "#" + std::to_string(static_cast<int>(content));
    if (auto it = visited.find(key); it != visited.end()) {
      if (it->second != MISSING_TEXTURE) {
        material.textures.push_back(it->second);
        material.fallback.textureMask.set(static_cast<size_t>(content));
      }
      return;
    }
    ModelTexture modelTexture{.name = name + (content == TextureContent::Albedo ? "" : "#" + std::to_string(static_cast<int>(content)))};
    modelTexture.texture.content = content;
    modelTexture.texture.color = DefaultColorSpace(content);
    auto loaded = false;
    if (embedded && embedded->mHeight == 0) {
      // A file's bytes, its format named by `achFormatHint`, which stb_image does not need. Not baked:
      // with no file of its own there is nothing to tell a stale bake by.
      loaded = ReadTexturePixels(modelTexture.texture, reinterpret_cast<const unsigned char *>(embedded->pcData), embedded->mWidth);
      if (loaded)
        PrepareTexturePixels(modelTexture.texture);
    } else if (embedded) {
      // Raw texels, blue first.
      auto &texture = modelTexture.texture;
      texture.width = static_cast<int>(embedded->mWidth);
      texture.height = static_cast<int>(embedded->mHeight);
      texture.data.resize(static_cast<size_t>(texture.width) * texture.height * 4);
      for (size_t t = 0; t < static_cast<size_t>(texture.width) * texture.height; ++t) {
        const auto &texel = embedded->pcData[t];
        texture.data[t * 4 + 0] = texel.r;
        texture.data[t * 4 + 1] = texel.g;
        texture.data[t * 4 + 2] = texel.b;
        texture.data[t * 4 + 3] = texel.a;
      }
      PrepareTexturePixels(texture);
      loaded = true;
    } else if (resolved.empty())
      spdlog::warn("[AssetManager] Texture '{}' is neither beside the model nor in a texture folder around it, so it is left out", std::filesystem::path(name).filename().string());
    else
      // The bake when there is one, which skips the decode, the mips and the compression.
      loaded = PrepareTextureCached(modelTexture.texture, resolved);
    if (!loaded) {
      visited.insert({key, MISSING_TEXTURE});
      return;
    }
    const auto textureIndex = static_cast<unsigned int>(model.textures.size());
    visited.insert({key, textureIndex});
    material.textures.push_back(textureIndex);
    material.fallback.textureMask.set(static_cast<size_t>(content));
    model.textures.push_back(std::move(modelTexture));
    // One map a slot: the shader reads one.
    return;
  }
}
auto LoadMesh(const aiMesh &aiMesh, ModelAsset &model, BoundingBox &bounds, unsigned int parent, const std::string &fallbackName) -> unsigned int {
  const unsigned int index = model.meshes.size();
  model.meshes.emplace_back();
  auto &modelMesh = model.meshes.back();
  modelMesh.name = aiMesh.mName.Empty() ? fallbackName : aiMesh.mName.C_Str();
  modelMesh.parent = parent;
  // both counts are known up front, so grow once rather than reallocating and moving log2(n) times
  modelMesh.mesh.vertices.reserve(aiMesh.mNumVertices);
  for (auto i = 0; i < aiMesh.mNumVertices; ++i) {
    modelMesh.mesh.vertices.emplace_back();
    auto &vertex = modelMesh.mesh.vertices.back();
    vertex.position = glm::vec3(aiMesh.mVertices[i].x, aiMesh.mVertices[i].y, aiMesh.mVertices[i].z);
    bounds.min = glm::min(bounds.min, vertex.position);
    bounds.max = glm::max(bounds.max, vertex.position);
    if (aiMesh.mNormals)
      vertex.normal = glm::vec3(aiMesh.mNormals[i].x, aiMesh.mNormals[i].y, aiMesh.mNormals[i].z);
    if (aiMesh.mTangents)
      vertex.tangent = glm::vec3(aiMesh.mTangents[i].x, aiMesh.mTangents[i].y, aiMesh.mTangents[i].z);
    vertex.boneIds = glm::ivec4(-1);
    if (aiMesh.mTextureCoords[0]) {
      glm::vec2 texCoord{};
      texCoord.x = aiMesh.mTextureCoords[0][i].x;
      texCoord.y = 1.f - aiMesh.mTextureCoords[0][i].y;
      vertex.texture = texCoord;
    } else
      vertex.texture = glm::vec2(0.f);
    // The first set only, as with the texture coordinates; a mesh without one keeps the white
    // `Vertex` starts with, so its material's colour shows unchanged. Taken as the file gives it,
    // like the material's own colour above: glTF's are linear already.
    if (aiMesh.mColors[0])
      vertex.color = glm::vec4(aiMesh.mColors[0][i].r, aiMesh.mColors[0][i].g, aiMesh.mColors[0][i].b, aiMesh.mColors[0][i].a);
  }
  auto indexCount = 0u;
  for (auto i = 0; i < aiMesh.mNumFaces; ++i)
    indexCount += aiMesh.mFaces[i].mNumIndices;
  modelMesh.mesh.indices.reserve(indexCount);
  for (auto i = 0; i < aiMesh.mNumFaces; ++i) {
    const auto &face = aiMesh.mFaces[i];
    for (auto j = 0; j < face.mNumIndices; ++j)
      modelMesh.mesh.indices.push_back(face.mIndices[j]);
  }
  const auto vertexCount = modelMesh.mesh.vertices.size();
  std::unordered_map<std::string, int> boneNameToId;
  for (auto i = 0; i < aiMesh.mNumBones; ++i) {
    auto bone = aiMesh.mBones[i];
    const auto boneName(bone->mName.C_Str());
    auto boneId = 0u;
    if (auto it = boneNameToId.find(boneName); it != boneNameToId.end())
      boneId = it->second;
    else {
      boneId = static_cast<int>(boneNameToId.size());
      boneNameToId[boneName] = boneId;
      modelMesh.bones.push_back({.name = boneName, .offsetMatrix = AssimpToGlmMat4(bone->mOffsetMatrix)});
    }
    for (auto j = 0; j < bone->mNumWeights; ++j) {
      const auto vertexId = bone->mWeights[j].mVertexId;
      if (vertexId >= vertexCount)
        continue;
      const auto weight = bone->mWeights[j].mWeight;
      for (auto k = 0; k < 4; ++k)
        if (modelMesh.mesh.vertices[vertexId].boneIds[k] < 0) {
          modelMesh.mesh.vertices[vertexId].boneIds[k] = boneId;
          modelMesh.mesh.vertices[vertexId].boneWeights[k] = weight;
          break;
        }
    }
  }
  // A vertex of a skinned mesh that arrives with no weight at all is drawn by the figure's own
  // matrix and nothing else -- standing where the bind pose had it while the rest of its box moves
  // with the bone, which stretches a sliver of a triangle from the limb to wherever the limb was at
  // rest. Assimp hands back such a vertex from a glTF whose every vertex is weighted (one corner of
  // a glove on the duel's fighter, named for a bone at a weight of nought), so it is repaired here
  // rather than trusted: it takes the weights
  // of the nearest vertex that has any, which for a box of one bone is the bone it belongs to.
  if (aiMesh.mNumBones > 0) {
    // By the weights and not by the bone ids: the vertex this is for arrives with a bone named and a
    // weight of nought for it.
    const auto Weighted = [](const Vertex &vertex) {
      auto total = .0f;
      for (auto k = 0; k < 4; ++k)
        if (vertex.boneIds[k] >= 0)
          total += vertex.boneWeights[k];
      return total > .0f;
    };
    auto repaired = 0;
    for (auto &vertex : modelMesh.mesh.vertices) {
      if (Weighted(vertex))
        continue;
      const Vertex *nearest{};
      auto best = std::numeric_limits<float>::max();
      for (const auto &other : modelMesh.mesh.vertices)
        if (Weighted(other))
          if (const auto distance = glm::distance(vertex.position, other.position); distance < best) {
            best = distance;
            nearest = &other;
          }
      if (!nearest)
        break;
      vertex.boneIds = nearest->boneIds;
      vertex.boneWeights = nearest->boneWeights;
      ++repaired;
    }
    if (repaired > 0)
      spdlog::warn("[ModelImport] {} vertices of {} had no bone weights and took their nearest neighbour's", repaired, modelMesh.name);
    for (auto &vertex : modelMesh.mesh.vertices)
      for (auto k = 0; k < 4; ++k)
        if (vertex.boneIds[k] < 0)
          vertex.boneIds[k] = 0;
  }
  return index;
}
auto LoadNode(std::unordered_map<std::string, unsigned int> &visited, const aiNode &aiNode, const aiScene &aiScene, ModelAsset &model, const std::filesystem::path &path, const std::string &fallbackName, int parent) -> unsigned int {
  const unsigned int index = model.nodes.size();
  model.nodes.emplace_back();
  model.nodes[index].name = aiNode.mName.Empty() ? fallbackName : aiNode.mName.C_Str();
  model.nodes[index].transform = AssimpToGlmMat4(aiNode.mTransformation);
  model.nodes[index].parent = parent;
  for (auto i = 0; i < aiNode.mNumMeshes; ++i) {
    const auto meshId = aiNode.mMeshes[i];
    const auto aiMesh = aiScene.mMeshes[meshId];
    const auto meshIndex = LoadMesh(*aiMesh, model, model.nodes[index].bounds, index, fallbackName);
    model.nodes[index].meshes.push_back(meshIndex);
    auto &mesh = model.meshes.back();
    const auto matId = aiMesh->mMaterialIndex;
    if (matId >= 0 && matId < aiScene.mNumMaterials) {
      const auto aiMaterial = aiScene.mMaterials[matId];
      const auto materialIndex = LoadMaterial(visited, *aiMaterial, model, aiScene, path);
      mesh.material = materialIndex;
    }
  }
  for (auto i = 0; i < aiNode.mNumChildren; ++i) {
    const auto childIndex = LoadNode(visited, *aiNode.mChildren[i], aiScene, model, path, fallbackName, index);
    model.nodes[index].children.push_back(childIndex);
    const auto &childNode = model.nodes[childIndex];
    auto &node = model.nodes[index];
    node.bounds.min = glm::min(node.bounds.min, childNode.bounds.min);
    node.bounds.max = glm::max(node.bounds.max, childNode.bounds.max);
  }
  if (aiNode.mNumMeshes == 0 && aiNode.mNumChildren == 0)
    model.nodes[index].bounds = {.min = glm::vec3(.0f), .max = glm::vec3(.0f)};
  return index;
}
auto ParseAnimations(const aiScene &aiScene, ModelAsset &model) -> void {
  for (auto i = 0; i < aiScene.mNumAnimations; ++i) {
    const auto aiAnim = aiScene.mAnimations[i];
    model.animations.emplace_back();
    auto &clip = model.animations.back();
    clip.name = aiAnim->mName.Empty() ? ("Animation" + std::to_string(i)) : aiAnim->mName.C_Str();
    clip.duration = static_cast<float>(aiAnim->mDuration);
    clip.ticksPerSecond = aiAnim->mTicksPerSecond > 0.0 ? static_cast<float>(aiAnim->mTicksPerSecond) : 25.f;
    for (auto j = 0; j < aiAnim->mNumChannels; ++j) {
      const auto aiChannel = aiAnim->mChannels[j];
      clip.channels.emplace_back();
      auto &channel = clip.channels.back();
      channel.nodeName = aiChannel->mNodeName.C_Str();
      for (auto k = 0; k < aiChannel->mNumPositionKeys; ++k) {
        const auto &key = aiChannel->mPositionKeys[k];
        channel.positions.push_back({.time = static_cast<float>(key.mTime), .value = glm::vec3(key.mValue.x, key.mValue.y, key.mValue.z)});
      }
      for (auto k = 0; k < aiChannel->mNumRotationKeys; ++k) {
        const auto &key = aiChannel->mRotationKeys[k];
        channel.rotations.push_back({.time = static_cast<float>(key.mTime), .value = glm::quat(key.mValue.w, key.mValue.x, key.mValue.y, key.mValue.z)});
      }
      for (auto k = 0; k < aiChannel->mNumScalingKeys; ++k) {
        const auto &key = aiChannel->mScalingKeys[k];
        channel.scales.push_back({.time = static_cast<float>(key.mTime), .value = glm::vec3(key.mValue.x, key.mValue.y, key.mValue.z)});
      }
    }
  }
}
} // namespace kuki
