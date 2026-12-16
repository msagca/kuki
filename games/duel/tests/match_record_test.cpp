#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <match_record.hpp>
#include <span>
#include <string>
#include <vector>
// The duel's record of a match: noted a tick at a time, a rollback's ticks taking the place of the
// guesses they correct, and saved and read back as text.
using namespace kuki;
using duel::MatchRecord;
namespace {
using Pair = std::array<ButtonMask, 2>;
/// Rules that do nothing, for the record to be noted through.
class NoRules final : public RollbackGame {
public:
  auto Advance(const int64_t, const std::span<const ButtonMask>, const bool) -> void override {}
  auto Save(std::vector<std::byte> &) const -> void override {}
  auto Load(const std::span<const std::byte>) -> void override {}
};
} // namespace
TEST(MatchRecord, KeepsOnlyTheTicksTheButtonsChangedOn) {
  MatchRecord record;
  record.Note(0, {});
  record.Note(1, {4, 0});
  record.Note(2, {4, 0});
  record.Note(3, {4, 1});
  record.Note(4, {4, 1});
  EXPECT_EQ(record.changes.size(), 2u);
  EXPECT_EQ(record.length, 5);
  EXPECT_EQ(record.At(0), (Pair{0, 0}));
  EXPECT_EQ(record.At(2), (Pair{4, 0}));
  EXPECT_EQ(record.At(4), (Pair{4, 1}));
  EXPECT_EQ(record.At(400), (Pair{4, 1}));
}
TEST(MatchRecord, ATickRunAgainReplacesItAndEveryTickAfter) {
  MatchRecord record;
  duel::RecordedRules rules(std::make_shared<NoRules>(), std::shared_ptr<MatchRecord>(&record, [](MatchRecord *) {}));
  // Ticks 2 to 4 run on a guess that the other held nothing, then again with what they pressed.
  const std::array<Pair, 5> guessed{Pair{1, 0}, Pair{1, 0}, Pair{1, 0}, Pair{3, 0}, Pair{3, 0}};
  for (int64_t tick = 0; tick < 5; ++tick)
    rules.Advance(tick, guessed[static_cast<size_t>(tick)], false);
  for (int64_t tick = 2; tick < 5; ++tick)
    rules.Advance(tick, Pair{tick == 2 ? 1u : 3u, 8}, true);
  EXPECT_EQ(record.length, 5);
  EXPECT_EQ(record.At(1), (Pair{1, 0}));
  EXPECT_EQ(record.At(2), (Pair{1, 8}));
  EXPECT_EQ(record.At(4), (Pair{3, 8}));
  EXPECT_EQ(record.changes.size(), 3u);
}
TEST(MatchRecord, ReadsBackWhatItSaved) {
  MatchRecord record{.fighters = {2, 5}, .stage = 3};
  for (int64_t tick = 0; tick < 300; ++tick)
    record.Note(tick, {static_cast<ButtonMask>(tick / 7 % 5), static_cast<ButtonMask>(tick / 11 % 3)});
  const auto path = std::filesystem::temp_directory_path() / "kuki_duel_match_record.txt";
  ASSERT_TRUE(record.Save(path));
  std::string error;
  const auto read = MatchRecord::Load(path, error);
  std::filesystem::remove(path);
  ASSERT_TRUE(read) << error;
  EXPECT_EQ(read->fighters, record.fighters);
  EXPECT_EQ(read->stage, record.stage);
  EXPECT_EQ(read->length, record.length);
  for (int64_t tick = 0; tick < record.length; ++tick)
    ASSERT_EQ(read->At(tick), record.At(tick)) << "at tick " << tick;
}
TEST(MatchRecord, SaysWhyAFileIsNotAMatch) {
  const auto path = std::filesystem::temp_directory_path() / "kuki_duel_not_a_match.txt";
  const auto Refused = [&](const std::string &text) {
    std::ofstream(path) << text;
    std::string error;
    const auto read = MatchRecord::Load(path, error);
    return !read && !error.empty();
  };
  EXPECT_TRUE(Refused("chess game 1\n"));
  EXPECT_TRUE(Refused("duel match 1\nfighters 0 1\nlength 9\n"));
  EXPECT_TRUE(Refused("duel match 1\nfighters 0 1\nstage 0\nlength 9\n4 1 0\n2 0 0\n"));
  EXPECT_TRUE(Refused("duel match 1\nfighters 0 1\nstage 0\nlength 9\n4 one 0\n"));
  EXPECT_FALSE(Refused("duel match 1\nfighters 0 1\nstage 0\nlength 9\n2 1 0\n4 0 0\n"));
  std::filesystem::remove(path);
}
