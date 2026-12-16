#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <gesture.hpp>
#include <memory>
#include <optional>
#include <rollback.hpp>
#include <span>
#include <string>
#include <vector>
namespace duel {
/// @brief A match as the duel keeps it, to be played again: who fought, where, and what each seat
/// pressed when.
///
/// The rules are deterministic, so the buttons are the whole of what happened; a match is the
/// fighters and the stage it opened on, and each seat's buttons from the tick they changed. A
/// fighter or stage changed during the match is left out, as it changes only the picture.
///
/// Saved as text, a line each: `duel match 1`, `fighters <a> <b>` and `stage <n>` by their place in
/// the roster and the stage list, `length <ticks>`, then `<tick> <buttons> <buttons>` for each
/// change, the masks as numbers.
struct MatchRecord {
  struct Change {
    int64_t tick{};
    std::array<kuki::ButtonMask, 2> buttons{};
  };
  std::array<size_t, 2> fighters{};
  size_t stage{};
  /// The number of ticks played, which is one past the last.
  int64_t length{};
  /// When the buttons changed, in order of tick. Before the first nothing is held.
  std::vector<Change> changes;
  /// @brief Notes a tick's buttons. A tick run again, as a rollback does, takes the place of what
  /// was noted for it and for every tick after.
  auto Note(const int64_t tick, const std::array<kuki::ButtonMask, 2> &) -> void;
  /// @brief The buttons held on a tick: the last change at or before it, or none before the first.
  auto At(const int64_t tick) const -> std::array<kuki::ButtonMask, 2>;
  /// @brief Writes the first `length` ticks.
  auto Save(const std::filesystem::path &) const -> bool;
  /// @brief Reads a record back, or says in `error` why it cannot.
  static auto Load(const std::filesystem::path &, std::string &error) -> std::optional<MatchRecord>;
};
/// @brief The rules as handed to the network system, noting each tick's buttons in a record on the
/// way: alone every tick once, over a network a tick again whenever it is run again.
class RecordedRules final : public kuki::RollbackGame {
public:
  RecordedRules(std::shared_ptr<kuki::RollbackGame>, std::shared_ptr<MatchRecord>);
  auto Advance(const int64_t tick, const std::span<const kuki::ButtonMask> buttons, const bool replay) -> void override;
  auto Save(std::vector<std::byte> &) const -> void override;
  auto Load(const std::span<const std::byte>) -> void override;
private:
  std::shared_ptr<kuki::RollbackGame> rules;
  std::shared_ptr<MatchRecord> record;
};
} // namespace duel
