#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <launch_path.hpp>
#include <ostream>
#include <spdlog/spdlog.h>
#include <stb_dxt.h>
#include <stb_image.h>
#include <string_view>
#include <system_error>
#include <texture.hpp>
#include <thread>
#include <vector>
namespace kuki {
namespace {
  /// @brief Largest blob a bake may declare, as a guard against a corrupt header asking for an
  /// allocation that would fail far less gracefully than a cache miss.
  constexpr uint64_t MAX_CACHED_BLOB_BYTES = 1ull << 32;
  /// @brief Smallest side a level may have and still be worth a block format: a block covers four
  /// texels a side whatever the level's size, so a 2x2 level costs what a 4x4 one does.
  constexpr int MIN_BLOCK_SIDE = 4;
  auto BlockBytes(const TextureCompression compression) -> size_t {
    switch (compression) {
    case TextureCompression::BC1:
    case TextureCompression::BC4:
      return 8;
    case TextureCompression::BC3:
    case TextureCompression::BC5:
      return 16;
    default:
      return 0;
    }
  }
  /// @brief Whether every texel carries the same value in red, green and blue.
  ///
  /// Decides whether a mask may go to BC4, which keeps one channel. Occlusion, roughness and
  /// metalness are each read from a different channel, so a texture bound to more than one of those
  /// slots at once carries three masks and would lose two of them. The texels say which it is.
  auto IsGreyscale(const std::vector<unsigned char> &texels) -> bool {
    for (size_t i = 0; i + 4 <= texels.size(); i += 4)
      if (texels[i] != texels[i + 1] || texels[i] != texels[i + 2])
        return false;
    return true;
  }
  auto HasTransparency(const std::vector<unsigned char> &texels) -> bool {
    for (size_t i = 3; i < texels.size(); i += 4)
      if (texels[i] != 255)
        return true;
    return false;
  }
  auto ChooseCompression(const Texture &texture) -> TextureCompression {
    switch (texture.content) {
    case TextureContent::Normal:
      return TextureCompression::BC5;
    case TextureContent::Occlusion:
    case TextureContent::Roughness:
    case TextureContent::Metalness:
      return IsGreyscale(texture.data) ? TextureCompression::BC4 : TextureCompression::BC1;
    default:
      return HasTransparency(texture.data) ? TextureCompression::BC3 : TextureCompression::BC1;
    }
  }
  /// @brief An sRGB byte's linear value, looked up rather than worked out four times a texel.
  auto SRGBToLinear() -> const std::array<float, 256> & {
    static const auto table = [] {
      std::array<float, 256> values{};
      for (auto i = 0; i < 256; ++i) {
        const auto c = static_cast<float>(i) / 255.f;
        values[i] = c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
      }
      return values;
    }();
    return table;
  }
  auto LinearToSRGB(const float linear) -> unsigned char {
    const auto c = std::clamp(linear, .0f, 1.f);
    const auto encoded = c <= .0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - .055f;
    return static_cast<unsigned char>(std::lround(encoded * 255.f));
  }
  /// @brief Halves a level by averaging each 2x2 square, in the space its values live in.
  ///
  /// A box filter, which for an exact halving is what a resampler comes to anyway. Colour is averaged
  /// as light, through the sRGB curve and back; masks and normals are already linear and are averaged
  /// as they are. Alpha is never on the curve.
  auto HalveLevel(const std::vector<unsigned char> &source, const int width, const int height, const bool srgb) -> std::vector<unsigned char> {
    const auto halfWidth = width / 2;
    const auto halfHeight = height / 2;
    std::vector<unsigned char> half(static_cast<size_t>(halfWidth) * halfHeight * 4);
    const auto &toLinear = SRGBToLinear();
    for (auto y = 0; y < halfHeight; ++y)
      for (auto x = 0; x < halfWidth; ++x)
        for (auto channel = 0; channel < 4; ++channel) {
          const auto At = [&](const int sx, const int sy) { return source[(static_cast<size_t>(sy) * width + sx) * 4 + channel]; };
          const unsigned char texels[4]{At(2 * x, 2 * y), At(2 * x + 1, 2 * y), At(2 * x, 2 * y + 1), At(2 * x + 1, 2 * y + 1)};
          auto &out = half[(static_cast<size_t>(y) * halfWidth + x) * 4 + channel];
          if (srgb && channel < 3)
            out = LinearToSRGB((toLinear[texels[0]] + toLinear[texels[1]] + toLinear[texels[2]] + toLinear[texels[3]]) * .25f);
          else
            out = static_cast<unsigned char>((texels[0] + texels[1] + texels[2] + texels[3] + 2) / 4);
        }
    return half;
  }
  /// @brief Encodes a band of block rows, padding the edge blocks by repeating the last row and column.
  auto CompressBlockRows(const TextureCompression compression, const std::vector<unsigned char> &source, const int width, const int height, unsigned char *destination, const int firstRow, const int lastRow) -> void {
    const auto blocksWide = (width + 3) / 4;
    const auto blockBytes = BlockBytes(compression);
    for (auto blockY = firstRow; blockY < lastRow; ++blockY)
      for (auto blockX = 0; blockX < blocksWide; ++blockX) {
        unsigned char block[64]{};
        for (auto y = 0; y < 4; ++y)
          for (auto x = 0; x < 4; ++x) {
            const auto sampleX = std::min(blockX * 4 + x, width - 1);
            const auto sampleY = std::min(blockY * 4 + y, height - 1);
            std::memcpy(block + (static_cast<size_t>(y) * 4 + x) * 4, source.data() + (static_cast<size_t>(sampleY) * width + sampleX) * 4, 4);
          }
        auto *target = destination + (static_cast<size_t>(blockY) * blocksWide + blockX) * blockBytes;
        switch (compression) {
        case TextureCompression::BC1:
          stb_compress_dxt_block(target, block, 0, STB_DXT_HIGHQUAL);
          break;
        case TextureCompression::BC3:
          stb_compress_dxt_block(target, block, 1, STB_DXT_HIGHQUAL);
          break;
        case TextureCompression::BC4: {
          unsigned char red[16];
          for (auto i = 0; i < 16; ++i)
            red[i] = block[i * 4];
          stb_compress_bc4_block(target, red);
          break;
        }
        case TextureCompression::BC5: {
          unsigned char redGreen[32];
          for (auto i = 0; i < 16; ++i) {
            redGreen[i * 2] = block[i * 4];
            redGreen[i * 2 + 1] = block[i * 4 + 1];
          }
          stb_compress_bc5_block(target, redGreen);
          break;
        }
        default:
          break;
        }
      }
  }
  /// @brief Encodes one level, its block rows split across the cores.
  ///
  /// Encoding a 4K texture costs hundreds of milliseconds optimised and seconds not, several times
  /// what decoding it does. Blocks never read each other, so bands of rows divide with nothing shared
  /// but the read-only source.
  auto CompressLevel(const TextureCompression compression, const std::vector<unsigned char> &source, const int width, const int height, unsigned char *destination) -> void {
    const auto blocksHigh = (height + 3) / 4;
    const auto cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    const auto workers = std::min(cores, blocksHigh);
    if (workers <= 1) {
      CompressBlockRows(compression, source, width, height, destination, 0, blocksHigh);
      return;
    }
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(workers) - 1);
    const auto rowsEach = (blocksHigh + workers - 1) / workers;
    for (auto worker = 1; worker < workers; ++worker) {
      const auto firstRow = worker * rowsEach;
      const auto lastRow = std::min(firstRow + rowsEach, blocksHigh);
      if (firstRow >= lastRow)
        break;
      threads.emplace_back([&, firstRow, lastRow] { CompressBlockRows(compression, source, width, height, destination, firstRow, lastRow); });
    }
    CompressBlockRows(compression, source, width, height, destination, 0, std::min(rowsEach, blocksHigh));
    for (auto &thread : threads)
      thread.join();
  }
  auto TakeDecoded(Texture &texture, unsigned char *decoded, const int width, const int height) -> bool {
    if (!decoded)
      return false;
    texture.width = width;
    texture.height = height;
    texture.compression = TextureCompression::None;
    texture.levels.clear();
    texture.data.assign(decoded, decoded + static_cast<size_t>(width) * height * 4);
    stbi_image_free(decoded);
    return true;
  }
  constexpr char CACHE_MAGIC[4]{'K', 'T', 'E', 'X'};
  constexpr uint64_t FNV_OFFSET = 14695981039346656037ull;
  constexpr uint64_t FNV_PRIME = 1099511628211ull;
  /// @brief FNV-1a over the bake's inputs, written out because the result names a file that outlives
  /// the process, where `std::hash` need only agree with itself within one run.
  auto HashBytes(uint64_t hash, const void *data, const size_t size) -> uint64_t {
    const auto *bytes = static_cast<const unsigned char *>(data);
    for (size_t i = 0; i < size; ++i) {
      hash ^= bytes[i];
      hash *= FNV_PRIME;
    }
    return hash;
  }
  template <typename T>
  auto WriteScalar(std::ostream &out, const T value) -> void {
    out.write(reinterpret_cast<const char *>(&value), sizeof(T));
  }
  template <typename T>
  auto ReadScalar(std::istream &in, T &value) -> bool {
    in.read(reinterpret_cast<char *>(&value), sizeof(T));
    return static_cast<bool>(in);
  }
  /// @brief The source's size and modification time, which is what makes a bake stale: a hash of the
  /// texels would be exact, but reading the file to decide whether to read the file defeats the point.
  auto GetSourceStamp(const std::string &source, uint64_t &size, int64_t &time) -> bool {
    std::error_code ec;
    const auto path = std::filesystem::path(source);
    const auto bytes = std::filesystem::file_size(path, ec);
    if (ec)
      return false;
    const auto written = std::filesystem::last_write_time(path, ec);
    if (ec)
      return false;
    size = static_cast<uint64_t>(bytes);
    time = written.time_since_epoch().count();
    return true;
  }
  /// @brief Loads a texture's bake. A miss is silent and ordinary, and anything unexpected in the
  /// file is a miss too, so a truncated bake costs one wasted read rather than a corrupt upload.
  auto ReadCachedTexture(Texture &texture) -> bool {
    const auto path = GetTextureCachePath(texture);
    if (path.empty())
      return false;
    uint64_t sourceBytes{};
    int64_t sourceTime{};
    if (!GetSourceStamp(texture.source, sourceBytes, sourceTime))
      return false;
    std::ifstream in(path, std::ios::binary);
    if (!in)
      return false;
    char magic[4]{};
    in.read(magic, sizeof(magic));
    if (!in || std::memcmp(magic, CACHE_MAGIC, sizeof(magic)) != 0)
      return false;
    uint32_t version{};
    uint64_t bakedBytes{};
    int64_t bakedTime{};
    if (!ReadScalar(in, version) || version != TEXTURE_CACHE_VERSION || !ReadScalar(in, bakedBytes) || !ReadScalar(in, bakedTime))
      return false;
    // The source was edited or replaced since, so the bake describes an old image.
    if (bakedBytes != sourceBytes || bakedTime != sourceTime)
      return false;
    int32_t width{};
    int32_t height{};
    uint8_t compression{};
    uint32_t levelCount{};
    uint64_t blobBytes{};
    if (!ReadScalar(in, width) || !ReadScalar(in, height) || !ReadScalar(in, compression) || !ReadScalar(in, levelCount) || !ReadScalar(in, blobBytes))
      return false;
    if (levelCount == 0 || levelCount > 32 || blobBytes == 0 || blobBytes > MAX_CACHED_BLOB_BYTES)
      return false;
    std::vector<TextureLevel> levels(levelCount);
    auto expected = size_t{};
    for (auto &level : levels) {
      int32_t levelWidth{};
      int32_t levelHeight{};
      uint64_t offset{};
      uint64_t bytes{};
      if (!ReadScalar(in, levelWidth) || !ReadScalar(in, levelHeight) || !ReadScalar(in, offset) || !ReadScalar(in, bytes))
        return false;
      // One contiguous run, which is what the upload reads.
      if (offset != expected || bytes == 0 || offset + bytes > blobBytes)
        return false;
      level = {.width = levelWidth, .height = levelHeight, .offset = static_cast<size_t>(offset), .bytes = static_cast<size_t>(bytes)};
      expected += static_cast<size_t>(bytes);
    }
    if (expected != blobBytes)
      return false;
    std::vector<unsigned char> blob(static_cast<size_t>(blobBytes));
    in.read(reinterpret_cast<char *>(blob.data()), static_cast<std::streamsize>(blobBytes));
    if (in.gcount() != static_cast<std::streamsize>(blobBytes))
      return false;
    texture.width = width;
    texture.height = height;
    texture.compression = static_cast<TextureCompression>(compression);
    texture.levels = std::move(levels);
    texture.data = std::move(blob);
    return true;
  }
  /// @brief Writes a compressed chain out for the next run, to a temporary file renamed into place,
  /// so a reader sees a whole bake or none even when two loads race for the same one.
  auto WriteCachedTexture(const Texture &texture) -> bool {
    if (texture.compression == TextureCompression::None || texture.levels.empty() || texture.data.empty())
      return false;
    const auto path = GetTextureCachePath(texture);
    if (path.empty())
      return false;
    uint64_t sourceBytes{};
    int64_t sourceTime{};
    if (!GetSourceStamp(texture.source, sourceBytes, sourceTime))
      return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec)
      return false;
    auto temporary = path;
    temporary += std::format(".{:x}.tmp", std::hash<std::thread::id>{}(std::this_thread::get_id()));
    {
      std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
      if (!out)
        return false;
      out.write(CACHE_MAGIC, sizeof(CACHE_MAGIC));
      WriteScalar(out, TEXTURE_CACHE_VERSION);
      WriteScalar(out, sourceBytes);
      WriteScalar(out, sourceTime);
      WriteScalar(out, static_cast<int32_t>(texture.width));
      WriteScalar(out, static_cast<int32_t>(texture.height));
      WriteScalar(out, static_cast<uint8_t>(texture.compression));
      WriteScalar(out, static_cast<uint32_t>(texture.levels.size()));
      WriteScalar(out, static_cast<uint64_t>(texture.data.size()));
      for (const auto &level : texture.levels) {
        WriteScalar(out, static_cast<int32_t>(level.width));
        WriteScalar(out, static_cast<int32_t>(level.height));
        WriteScalar(out, static_cast<uint64_t>(level.offset));
        WriteScalar(out, static_cast<uint64_t>(level.bytes));
      }
      out.write(reinterpret_cast<const char *>(texture.data.data()), static_cast<std::streamsize>(texture.data.size()));
      if (!out)
        return false;
    }
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
      // Losing the race is fine: whoever won wrote the same bytes.
      std::filesystem::remove(temporary, ec);
      return false;
    }
    // Logged on the write and not the read, so a cold run says what it spends its time on.
    spdlog::info("[Texture] Baked {} ({} KB, {} levels)", std::filesystem::path(texture.source).filename().string(), texture.data.size() / 1024, texture.levels.size());
    return true;
  }
} // namespace
auto GetTextureCachePath(const Texture &texture) -> std::filesystem::path {
  if (texture.source.empty())
    return {};
  auto hash = HashBytes(FNV_OFFSET, texture.source.data(), texture.source.size());
  const auto content = static_cast<uint8_t>(texture.content);
  const auto color = static_cast<uint8_t>(texture.color);
  hash = HashBytes(hash, &content, sizeof(content));
  hash = HashBytes(hash, &color, sizeof(color));
  hash = HashBytes(hash, &TEXTURE_CACHE_VERSION, sizeof(TEXTURE_CACHE_VERSION));
  return GetUserDataPath() / "cache" / "texture" / (std::format("{:016x}", hash) + ".ktex");
}
auto ResolveTexturePath(const std::filesystem::path &modelFolder, const std::string &recorded) -> std::filesystem::path {
  static constexpr std::array<std::string_view, 5> TEXTURE_FOLDERS{"textures", "Textures", "texture", "maps", "Maps"};
  if (recorded.empty())
    return {};
  std::error_code ec;
  const auto Found = [&ec](const std::filesystem::path &candidate) { return std::filesystem::is_regular_file(candidate, ec); };
  auto portable = recorded;
  std::replace(portable.begin(), portable.end(), '\\', '/');
  const auto recordedPath = std::filesystem::path(portable);
  if (Found(recordedPath))
    return recordedPath.lexically_normal();
  if (Found(modelFolder / recordedPath))
    return (modelFolder / recordedPath).lexically_normal();
  const auto fileName = recordedPath.filename();
  if (fileName.empty())
    return {};
  std::vector<std::filesystem::path> roots{modelFolder};
  if (auto parent = modelFolder.parent_path(); !parent.empty() && parent != modelFolder)
    roots.push_back(parent);
  const auto recordedFolder = recordedPath.parent_path().filename();
  for (const auto &root : roots) {
    if (!recordedFolder.empty() && Found(root / recordedFolder / fileName))
      return (root / recordedFolder / fileName).lexically_normal();
    if (Found(root / fileName))
      return (root / fileName).lexically_normal();
    for (const auto folder : TEXTURE_FOLDERS)
      if (Found(root / folder / fileName))
        return (root / folder / fileName).lexically_normal();
  }
  return {};
}
auto ReadTexturePixels(Texture &texture, const std::filesystem::path &path) -> bool {
  int width{};
  int height{};
  int channels{};
  auto *decoded = stbi_load(path.string().c_str(), &width, &height, &channels, 4);
  if (!TakeDecoded(texture, decoded, width, height)) {
    spdlog::error("[Texture] Failed to read {}: {}", path.string(), stbi_failure_reason());
    return false;
  }
  return true;
}
auto ReadTexturePixels(Texture &texture, const unsigned char *bytes, const size_t size) -> bool {
  int width{};
  int height{};
  int channels{};
  auto *decoded = stbi_load_from_memory(bytes, static_cast<int>(size), &width, &height, &channels, 4);
  if (!TakeDecoded(texture, decoded, width, height)) {
    spdlog::error("[Texture] Failed to read an embedded image: {}", stbi_failure_reason());
    return false;
  }
  return true;
}
auto GetCompressedLevelBytes(const TextureCompression compression, const int width, const int height) -> size_t {
  const auto blocksWide = static_cast<size_t>((width + 3) / 4);
  const auto blocksHigh = static_cast<size_t>((height + 3) / 4);
  return blocksWide * blocksHigh * BlockBytes(compression);
}
auto GetTextureLevels(const Texture &texture) -> std::vector<TextureLevel> {
  if (!texture.levels.empty())
    return texture.levels;
  return {TextureLevel{.width = texture.width, .height = texture.height, .offset = 0, .bytes = texture.data.size()}};
}
auto PrepareTexturePixels(Texture &texture) -> bool {
  if (!texture.levels.empty())
    return texture.compression != TextureCompression::None;
  if (texture.content == TextureContent::Skybox || texture.data.size() < static_cast<size_t>(texture.width) * texture.height * 4)
    return false;
  if (texture.width <= 0 || texture.height <= 0 || texture.width % 4 != 0 || texture.height % 4 != 0)
    return false;
  const auto compression = ChooseCompression(texture);
  const auto srgb = texture.color == ColorSpace::sRGB;
  std::vector<std::vector<unsigned char>> raw;
  std::vector<TextureLevel> levels;
  raw.push_back(std::move(texture.data));
  auto width = texture.width;
  auto height = texture.height;
  auto total = size_t{};
  while (true) {
    const auto bytes = GetCompressedLevelBytes(compression, width, height);
    levels.push_back({.width = width, .height = height, .offset = total, .bytes = bytes});
    total += bytes;
    if (width / 2 < MIN_BLOCK_SIDE || height / 2 < MIN_BLOCK_SIDE)
      break;
    raw.push_back(HalveLevel(raw.back(), width, height, srgb));
    width /= 2;
    height /= 2;
  }
  std::vector<unsigned char> blocks(total);
  for (size_t level = 0; level < raw.size(); ++level)
    CompressLevel(compression, raw[level], levels[level].width, levels[level].height, blocks.data() + levels[level].offset);
  texture.data = std::move(blocks);
  texture.levels = std::move(levels);
  texture.compression = compression;
  return true;
}
auto PrepareTextureCached(Texture &texture, const std::filesystem::path &path) -> bool {
  texture.source = path.lexically_normal().generic_string();
  if (ReadCachedTexture(texture))
    return true;
  if (!ReadTexturePixels(texture, path))
    return false;
  if (PrepareTexturePixels(texture))
    WriteCachedTexture(texture);
  return true;
}
} // namespace kuki
