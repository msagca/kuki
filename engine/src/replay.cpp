#include <algorithm>
#include <cstring>
#include <format>
#include <iterator>
#include <replay.hpp>
using namespace kuki;
namespace {
/// The first bytes of every replay, and the layout's version after them. A change to the layout
/// raises the version, and a replay of another is refused by name rather than read wrongly.
constexpr std::array<char, 8> MAGIC{'K', 'U', 'K', 'I', 'R', 'P', 'L', 'Y'};
constexpr uint32_t FORMAT = 1;
/// What follows each record's kind.
constexpr uint8_t RUN = 1;
constexpr uint8_t CHECKSUM = 2;
/// The longest name a value may have, and the most values: a replay that says more is not one.
constexpr uint16_t LONGEST_NAME = 256;
constexpr uint32_t MOST_VALUES = 1024;
/// A cursor over the file's bytes that turns reading past the end into a flag, so that a cut-short
/// file is noticed once at the end and not at every field.
struct Cursor {
  std::span<const std::byte> bytes;
  size_t at{};
  bool short_{};
  auto Take(void *out, const size_t size) -> void {
    if (at + size > bytes.size()) {
      short_ = true;
      std::memset(out, 0, size);
      return;
    }
    std::memcpy(out, bytes.data() + at, size);
    at += size;
  }
  template <typename T>
  auto Read() -> T {
    T value{};
    Take(&value, sizeof(T));
    return value;
  }
  auto Done() const -> bool {
    return at >= bytes.size();
  }
};
} // namespace
ReplayWriter::~ReplayWriter() {
  Close();
}
auto ReplayWriter::Open(const std::filesystem::path &path, const ReplayHeader &header) -> bool {
  Close();
  file.open(path, std::ios::binary | std::ios::trunc);
  if (!file)
    return false;
  used = 0;
  run = {};
  runLength = 0;
  ticks = 0;
  Put(MAGIC.data(), MAGIC.size());
  Put(&FORMAT, sizeof(FORMAT));
  Put(&header.protocol, sizeof(header.protocol));
  Put(&header.tickRate, sizeof(header.tickRate));
  const auto count = static_cast<uint32_t>(header.values.size());
  Put(&count, sizeof(count));
  for (const auto &[name, value] : header.values) {
    const auto length = static_cast<uint16_t>(std::min<size_t>(name.size(), LONGEST_NAME));
    Put(&length, sizeof(length));
    Put(name.data(), length);
    Put(&value, sizeof(value));
  }
  const auto size = static_cast<uint32_t>(header.start.size());
  Put(&size, sizeof(size));
  Put(header.start.data(), header.start.size());
  Flush();
  return static_cast<bool>(file);
}
auto ReplayWriter::AddTick(const std::span<const ButtonMask, 2> buttons) -> void {
  if (!file.is_open())
    return;
  if (runLength > 0 && (buttons[0] != run[0] || buttons[1] != run[1] || runLength == UINT32_MAX))
    EndRun();
  run = {buttons[0], buttons[1]};
  ++runLength;
  ++ticks;
}
auto ReplayWriter::AddChecksum(const int64_t tick, const uint32_t hash) -> void {
  if (!file.is_open())
    return;
  Put(&CHECKSUM, sizeof(CHECKSUM));
  Put(&tick, sizeof(tick));
  Put(&hash, sizeof(hash));
}
auto ReplayWriter::Close() -> bool {
  if (!file.is_open())
    return true;
  EndRun();
  Flush();
  const auto ok = static_cast<bool>(file);
  file.close();
  return ok;
}
auto ReplayWriter::IsOpen() const -> bool {
  return file.is_open();
}
auto ReplayWriter::GetTicks() const -> int64_t {
  return ticks;
}
auto ReplayWriter::EndRun() -> void {
  if (runLength == 0)
    return;
  Put(&RUN, sizeof(RUN));
  Put(&runLength, sizeof(runLength));
  Put(run.data(), sizeof(ButtonMask) * run.size());
  runLength = 0;
}
auto ReplayWriter::Put(const void *data, const size_t size) -> void {
  const auto *bytes = static_cast<const std::byte *>(data);
  for (size_t done = 0; done < size;) {
    if (used == buffer.size())
      Flush();
    const auto part = std::min(size - done, buffer.size() - used);
    std::memcpy(buffer.data() + used, bytes + done, part);
    used += part;
    done += part;
  }
}
auto ReplayWriter::Flush() -> void {
  if (used > 0)
    file.write(reinterpret_cast<const char *>(buffer.data()), static_cast<std::streamsize>(used));
  used = 0;
}
auto Replay::Load(const std::filesystem::path &path, std::string &error) -> std::optional<Replay> {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = std::format("There is no replay at {}", path.string());
    return std::nullopt;
  }
  const std::vector<char> raw{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  Cursor cursor{std::as_bytes(std::span(raw))};
  std::array<char, MAGIC.size()> magic{};
  cursor.Take(magic.data(), magic.size());
  if (magic != MAGIC) {
    error = std::format("{} is not a replay", path.string());
    return std::nullopt;
  }
  if (const auto format = cursor.Read<uint32_t>(); format != FORMAT) {
    error = std::format("{} is a replay of another kind ({}, where this reads {})", path.string(), format, FORMAT);
    return std::nullopt;
  }
  Replay replay;
  auto &header = replay.header;
  header.protocol = cursor.Read<uint32_t>();
  header.tickRate = cursor.Read<int32_t>();
  const auto count = cursor.Read<uint32_t>();
  for (uint32_t index = 0; index < count && index < MOST_VALUES && !cursor.short_; ++index) {
    const auto length = std::min(cursor.Read<uint16_t>(), LONGEST_NAME);
    std::string name(length, '\0');
    cursor.Take(name.data(), length);
    header.values.emplace_back(std::move(name), cursor.Read<int64_t>());
  }
  const auto size = cursor.Read<uint32_t>();
  if (size > cursor.bytes.size() - std::min(cursor.at, cursor.bytes.size()))
    cursor.short_ = true;
  else {
    header.start.resize(size);
    cursor.Take(header.start.data(), size);
  }
  while (!cursor.short_ && !cursor.Done()) {
    const auto kind = cursor.Read<uint8_t>();
    if (kind == RUN) {
      const auto length = cursor.Read<uint32_t>();
      std::array<ButtonMask, 2> buttons{};
      cursor.Take(buttons.data(), sizeof(ButtonMask) * buttons.size());
      if (!cursor.short_)
        replay.ticks.insert(replay.ticks.end(), length, buttons);
    } else if (kind == CHECKSUM) {
      const auto tick = cursor.Read<int64_t>();
      const auto hash = cursor.Read<uint32_t>();
      if (!cursor.short_)
        replay.checksums.emplace_back(tick, hash);
    } else {
      error = std::format("{} is damaged past tick {}", path.string(), replay.ticks.size());
      return std::nullopt;
    }
  }
  if (cursor.short_) {
    error = std::format("{} is cut short", path.string());
    return std::nullopt;
  }
  std::ranges::sort(replay.checksums);
  return replay;
}
auto Replay::GetHeader() const -> const ReplayHeader & {
  return header;
}
auto Replay::GetLength() const -> int64_t {
  return static_cast<int64_t>(ticks.size());
}
auto Replay::GetButtons(const int64_t tick) const -> std::array<ButtonMask, 2> {
  return tick >= 0 && tick < GetLength() ? ticks[static_cast<size_t>(tick)] : std::array<ButtonMask, 2>{};
}
auto Replay::GetChecksum(const int64_t tick) const -> std::optional<uint32_t> {
  const auto found = std::ranges::lower_bound(checksums, tick, {}, &std::pair<int64_t, uint32_t>::first);
  if (found == checksums.end() || found->first != tick)
    return std::nullopt;
  return found->second;
}
auto Replay::GetValue(const std::string_view name) const -> std::optional<int64_t> {
  for (const auto &[key, value] : header.values)
    if (key == name)
      return value;
  return std::nullopt;
}
