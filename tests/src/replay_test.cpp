#include <array>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <netplay.hpp>
#include <replay.hpp>
#include <rollback.hpp>
#include <string>
#include <vector>
using namespace kuki;
namespace {
/// Two counters the buttons move and a digest of everything that has happened, so a tick run on
/// other buttons changes every state after it. `drift` adds something no button asked for, as a
/// change to the rules would.
class Counter final : public RollbackGame {
public:
  explicit Counter(const int32_t drift = 0)
    : drift(drift) {}
  std::array<int32_t, 2> count{};
  uint32_t digest{2166136261u};
  auto Advance(const int64_t tick, const std::span<const ButtonMask> buttons, const bool) -> void override {
    for (auto player = 0; player < 2; ++player)
      count[player] += static_cast<int32_t>(buttons[player]) + (tick % 97 == 96 ? drift : 0);
    digest = (digest ^ static_cast<uint32_t>(count[0] * 3 + count[1])) * 16777619u;
  }
  auto Save(std::vector<std::byte> &out) const -> void override {
    StateWriter writer(out);
    writer.Write(count[0]);
    writer.Write(count[1]);
    writer.Write(digest);
  }
  auto Load(const std::span<const std::byte> in) -> void override {
    StateReader reader(in);
    count[0] = reader.Read<int32_t>();
    count[1] = reader.Read<int32_t>();
    digest = reader.Read<uint32_t>();
  }
private:
  int32_t drift;
};
/// A player's buttons, held for a few ticks at a time as fingers are, so runs are both long and short.
auto Script(const int player, const int64_t tick) -> ButtonMask {
  return static_cast<ButtonMask>((tick / (3 + player * 5)) % 4);
}
auto TempPath(const std::string &name) -> std::filesystem::path {
  return std::filesystem::temp_directory_path() / ("kuki_" + name + ".kreplay");
}
/// Plays a match alone with scripted seats for `ticks` ticks, saving it to `path`.
auto Record(const std::filesystem::path &path, const int64_t ticks) -> std::shared_ptr<Counter> {
  auto rules = std::make_shared<Counter>();
  // Not where every match starts, so a replay that did not start from the header would show it.
  rules->count = {5, -7};
  ReplayHeader header{.protocol = 7, .tickRate = 60, .values = {{"stage", 3}}};
  rules->Save(header.start);
  auto recorder = std::make_shared<ReplayWriter>();
  EXPECT_TRUE(recorder->Open(path, header));
  NetplayConfig config;
  config.rules = rules;
  config.protocol = 7;
  config.seats = {[](const int64_t tick) { return Script(0, tick); }, [](const int64_t tick) { return Script(1, tick); }};
  config.recorder = recorder;
  Netplay match(std::move(config));
  for (int64_t tick = 0; tick < ticks; ++tick)
    match.Step(0, 1. / 60.);
  EXPECT_TRUE(recorder->Close());
  return rules;
}
/// Plays a replay with `rules` until it is over or has failed.
auto Play(const std::filesystem::path &path, std::shared_ptr<RollbackGame> rules, const uint32_t protocol = 7) -> std::unique_ptr<Netplay> {
  std::string error;
  auto replay = Replay::Load(path, error);
  EXPECT_TRUE(replay) << error;
  NetplayConfig config;
  config.rules = std::move(rules);
  config.protocol = protocol;
  config.playback = std::make_shared<const Replay>(std::move(*replay));
  // Seats that would play differently from the replay, which it must be played in place of.
  config.seats = {[](const int64_t) { return ButtonMask{1}; }, [](const int64_t) { return ButtonMask{2}; }};
  auto match = std::make_unique<Netplay>(std::move(config));
  for (auto step = 0; step < 10000 && !match->IsReplayOver() && match->GetPhase() != Netplay::Phase::Failed; ++step)
    match->Step(0, 1. / 60.);
  return match;
}
} // namespace
TEST(Replay, ReadsBackWhatWasWritten) {
  const auto path = TempPath("reads_back");
  ReplayHeader header{.protocol = 3, .tickRate = 60, .values = {{"fighter", 2}, {"seed", -9000000000}}, .start = {std::byte{1}, std::byte{2}, std::byte{3}}};
  {
    ReplayWriter writer;
    ASSERT_TRUE(writer.Open(path, header));
    for (int64_t tick = 0; tick < 5000; ++tick) {
      const std::array<ButtonMask, 2> buttons{Script(0, tick), Script(1, tick)};
      writer.AddTick(buttons);
      if (tick % 100 == 0)
        writer.AddChecksum(tick, static_cast<uint32_t>(tick * 7));
    }
    EXPECT_EQ(writer.GetTicks(), 5000);
    ASSERT_TRUE(writer.Close());
  }
  std::string error;
  const auto replay = Replay::Load(path, error);
  ASSERT_TRUE(replay) << error;
  EXPECT_EQ(replay->GetHeader().protocol, 3u);
  EXPECT_EQ(replay->GetHeader().tickRate, 60);
  EXPECT_EQ(replay->GetHeader().start, header.start);
  EXPECT_EQ(replay->GetValue("fighter"), 2);
  EXPECT_EQ(replay->GetValue("seed"), -9000000000);
  EXPECT_FALSE(replay->GetValue("stage"));
  ASSERT_EQ(replay->GetLength(), 5000);
  for (int64_t tick = 0; tick < 5000; ++tick) {
    const std::array<ButtonMask, 2> buttons{Script(0, tick), Script(1, tick)};
    ASSERT_EQ(replay->GetButtons(tick), buttons) << "tick " << tick;
  }
  EXPECT_EQ(replay->GetChecksum(300), 2100u);
  EXPECT_FALSE(replay->GetChecksum(301));
  std::filesystem::remove(path);
}
TEST(Replay, RefusesAFileThatIsNotOneOrIsCutShort) {
  const auto path = TempPath("refuses");
  {
    std::ofstream out(path, std::ios::binary);
    out << "not a replay at all";
  }
  std::string error;
  EXPECT_FALSE(Replay::Load(path, error));
  EXPECT_FALSE(error.empty());
  Record(path, 300);
  const auto size = std::filesystem::file_size(path);
  std::filesystem::resize_file(path, size - 3);
  error.clear();
  EXPECT_FALSE(Replay::Load(path, error));
  EXPECT_NE(error.find("cut short"), std::string::npos) << error;
  error.clear();
  EXPECT_FALSE(Replay::Load(TempPath("nowhere"), error));
  EXPECT_FALSE(error.empty());
  std::filesystem::remove(path);
}
TEST(Replay, PlaysTheMatchAgainExactly) {
  const auto path = TempPath("plays_again");
  const auto played = Record(path, 1000);
  auto rules = std::make_shared<Counter>();
  const auto match = Play(path, rules);
  EXPECT_EQ(match->GetPhase(), Netplay::Phase::Playing);
  EXPECT_TRUE(match->IsReplayOver());
  EXPECT_EQ(match->GetTick(), 1000);
  EXPECT_EQ(rules->count, played->count);
  EXPECT_EQ(rules->digest, played->digest);
  // Once over, a step does nothing.
  match->Step(0, 1. / 60.);
  EXPECT_EQ(rules->digest, played->digest);
  std::filesystem::remove(path);
}
TEST(Replay, StopsWhereTheRulesNoLongerAgree) {
  const auto path = TempPath("parts");
  Record(path, 1000);
  // Rules that do something the recorded ones did not, first on tick 96: the checksum before tick
  // 120 is the first to differ.
  const auto match = Play(path, std::make_shared<Counter>(1));
  EXPECT_EQ(match->GetPhase(), Netplay::Phase::Failed);
  EXPECT_EQ(match->GetTick(), 120);
  ASSERT_FALSE(match->GetStatus().empty());
  EXPECT_NE(match->GetStatus().front().find("120"), std::string::npos) << match->GetStatus().front();
  std::filesystem::remove(path);
}
TEST(Replay, IsPlayedOnlyByTheGameThatSavedIt) {
  const auto path = TempPath("other_game");
  Record(path, 100);
  const auto match = Play(path, std::make_shared<Counter>(), 8);
  EXPECT_EQ(match->GetPhase(), Netplay::Phase::Failed);
  EXPECT_EQ(match->GetTick(), 0);
  std::filesystem::remove(path);
}
TEST(Replay, WritesAButtonHeldForAMatchOnce) {
  const auto path = TempPath("held");
  const auto empty = TempPath("empty");
  {
    ReplayWriter none;
    ASSERT_TRUE(none.Open(empty, {}));
  }
  const auto header = std::filesystem::file_size(empty);
  std::filesystem::remove(empty);
  ReplayWriter writer;
  ASSERT_TRUE(writer.Open(path, {}));
  const std::array<ButtonMask, 2> held{5, 0};
  for (auto tick = 0; tick < 60 * 60 * 10; ++tick)
    writer.AddTick(held);
  ASSERT_TRUE(writer.Close());
  // Ten minutes of the same buttons are one run: its kind, its length and the two masks.
  EXPECT_EQ(std::filesystem::file_size(path) - header, 1u + 4u + 8u);
  std::string error;
  const auto replay = Replay::Load(path, error);
  ASSERT_TRUE(replay) << error;
  EXPECT_EQ(replay->GetLength(), 36000);
  EXPECT_EQ(replay->GetButtons(35999), held);
  std::filesystem::remove(path);
}
