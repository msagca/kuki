#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gesture.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>
namespace kuki {
/// @brief What a replay's match started from: the rules' state before the first tick, and the
/// choices the game made on its own that the rules do not hold.
struct KUKI_ENGINE_API ReplayHeader {
  /// The game and its version (`NetworkSystem::SetProtocol`). A replay is played only by a game that
  /// gives the same one.
  uint32_t protocol{};
  int32_t tickRate{};
  /// What the game named with `NetworkSystem::SetReplayValue`, read at the match's start: the duel's
  /// fighters and stage.
  std::vector<std::pair<std::string, int64_t>> values;
  /// The rules' `RollbackGame::Save` before the first tick.
  std::vector<std::byte> start;
};
/// @brief How many ticks apart a replay is checked against the rules, alone. Online it is the
/// session's own `RollbackConfig::checksumInterval`.
inline constexpr int64_t REPLAY_CHECKSUM_EVERY = 30;
/// @brief Writes a match to a file as it is played: its header, then every tick's buttons for both
/// seats, and now and then a checksum of the rules' state.
///
/// A replay is the buttons and not the pictures, as the rules give the same result from the same
/// buttons: a few bytes a tick, which a held button makes fewer, as a run of ticks with the same
/// buttons is written once. Written as it goes, through a buffer of fixed size, so recording takes
/// nothing from the heap once the match is under way, and a run that ends without closing it keeps
/// all but the last few ticks.
class KUKI_ENGINE_API ReplayWriter {
public:
  ReplayWriter() = default;
  ReplayWriter(const ReplayWriter &) = delete;
  auto operator=(const ReplayWriter &) -> ReplayWriter & = delete;
  ~ReplayWriter();
  /// @brief Starts a file with the header, replacing one that was there. False if it cannot be written.
  auto Open(const std::filesystem::path &, const ReplayHeader &) -> bool;
  /// @brief The next tick's buttons, ticks in order from the first.
  auto AddTick(const std::span<const ButtonMask, 2>) -> void;
  /// @brief A checksum of the rules' state before a tick (`HashState` of its `Save`), in any order.
  auto AddChecksum(const int64_t tick, const uint32_t hash) -> void;
  /// @brief Writes what is held and closes the file. False if any of it could not be written.
  auto Close() -> bool;
  auto IsOpen() const -> bool;
  /// @brief How many ticks have been added.
  auto GetTicks() const -> int64_t;
private:
  std::ofstream file;
  std::array<std::byte, 4096> buffer{};
  size_t used{};
  std::array<ButtonMask, 2> run{};
  uint32_t runLength{};
  int64_t ticks{};
  auto Put(const void *, const size_t) -> void;
  auto Flush() -> void;
  auto EndRun() -> void;
};
/// @brief A match read back from a file `ReplayWriter` wrote, whole, to be played tick by tick.
class KUKI_ENGINE_API Replay {
public:
  /// @brief Reads a replay, or says in `error` why it could not.
  static auto Load(const std::filesystem::path &, std::string &error) -> std::optional<Replay>;
  auto GetHeader() const -> const ReplayHeader &;
  /// @brief How many ticks it holds.
  auto GetLength() const -> int64_t;
  /// @brief Both seats' buttons on a tick, or nothing pressed past the end.
  auto GetButtons(const int64_t tick) const -> std::array<ButtonMask, 2>;
  /// @brief The checksum of the rules' state before a tick, where one was written.
  auto GetChecksum(const int64_t tick) const -> std::optional<uint32_t>;
  /// @brief A value the game named, where the replay has it.
  auto GetValue(const std::string_view) const -> std::optional<int64_t>;
private:
  ReplayHeader header;
  std::vector<std::array<ButtonMask, 2>> ticks;
  /// By tick.
  std::vector<std::pair<int64_t, uint32_t>> checksums;
};
} // namespace kuki
