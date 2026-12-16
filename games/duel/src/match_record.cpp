#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <match_record.hpp>
#include <utility>
using namespace kuki;
namespace duel {
namespace {
  constexpr const char *MAGIC = "duel match 1";
} // namespace
auto MatchRecord::Note(const int64_t tick, const std::array<ButtonMask, 2> &buttons) -> void {
  // A rollback runs its ticks again from the first it got wrong, in order, so whatever was noted
  // from there on is what it is about to run again.
  while (!changes.empty() && changes.back().tick >= tick)
    changes.pop_back();
  if (buttons != (changes.empty() ? std::array<ButtonMask, 2>{} : changes.back().buttons))
    changes.push_back({tick, buttons});
  length = tick + 1;
}
auto MatchRecord::At(const int64_t tick) const -> std::array<ButtonMask, 2> {
  const auto after = std::ranges::upper_bound(changes, tick, {}, &Change::tick);
  return after == changes.begin() ? std::array<ButtonMask, 2>{} : std::prev(after)->buttons;
}
auto MatchRecord::Save(const std::filesystem::path &path) const -> bool {
  std::ofstream out(path);
  out << MAGIC << "\nfighters " << fighters[0] << ' ' << fighters[1] << "\nstage " << stage << "\nlength " << length << '\n';
  for (const auto &change : changes)
    if (change.tick < length)
      out << change.tick << ' ' << change.buttons[0] << ' ' << change.buttons[1] << '\n';
  return static_cast<bool>(out);
}
auto MatchRecord::Load(const std::filesystem::path &path, std::string &error) -> std::optional<MatchRecord> {
  std::ifstream in(path);
  if (!in) {
    error = "it cannot be read";
    return std::nullopt;
  }
  std::string line;
  if (!std::getline(in, line) || line != MAGIC) {
    error = "it is not a duel's match";
    return std::nullopt;
  }
  MatchRecord record;
  std::string fighters;
  std::string stage;
  std::string length;
  in >> fighters >> record.fighters[0] >> record.fighters[1] >> stage >> record.stage >> length >> record.length;
  if (!in || fighters != "fighters" || stage != "stage" || length != "length") {
    error = "its fighters, stage or length are missing";
    return std::nullopt;
  }
  Change change;
  while (in >> change.tick >> change.buttons[0] >> change.buttons[1]) {
    if (!record.changes.empty() && change.tick <= record.changes.back().tick) {
      error = std::format("its tick {} is out of order", change.tick);
      return std::nullopt;
    }
    record.changes.push_back(change);
  }
  if (!in.eof()) {
    error = "a line of its buttons is not three numbers";
    return std::nullopt;
  }
  return record;
}
RecordedRules::RecordedRules(std::shared_ptr<RollbackGame> rules, std::shared_ptr<MatchRecord> record)
  : rules(std::move(rules)), record(std::move(record)) {}
auto RecordedRules::Advance(const int64_t tick, const std::span<const ButtonMask> buttons, const bool replay) -> void {
  record->Note(tick, {buttons.size() > 0 ? buttons[0] : ButtonMask{}, buttons.size() > 1 ? buttons[1] : ButtonMask{}});
  rules->Advance(tick, buttons, replay);
}
auto RecordedRules::Save(std::vector<std::byte> &out) const -> void {
  rules->Save(out);
}
auto RecordedRules::Load(const std::span<const std::byte> in) -> void {
  rules->Load(in);
}
} // namespace duel
