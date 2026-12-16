#include <algorithm>
#include <application.hpp>
#include <application_internal.hpp>
#include <command_line.hpp>
#include <format>
#include <network_system.hpp>
#include <spdlog/spdlog.h>
using namespace kuki;
namespace {
/// How big the lines in the corner are, how far apart, and how far in from the edge.
constexpr float STATUS_SIZE = 16.f;
constexpr float STATUS_SPACING = 22.f;
constexpr float STATUS_MARGIN = 24.f;
} // namespace
NetworkSystem::NetworkSystem(Application &app)
  : System(std::in_place_type<NetworkSystem>, app) {}
void NetworkSystem::Start() {
  // Here and not in the constructor. The application builds its systems as temporaries and moves
  // them into place, so an address taken at construction is one that is gone by the time it is used.
  Internal(app).SetNetwork(this);
  std::string error;
  const auto arguments = GetCommandLineArguments();
  options = ParseNetworkOptions(arguments, error);
  if (!error.empty())
    spdlog::error("[Network] {}", error);
  botAlone = HasFlag(arguments, BOT_FLAG);
  recordingVideo = HasFlag(arguments, RECORD_FLAG);
  if (const auto path = GetFlagValue(arguments, SAVE_REPLAY_FLAG))
    savePath = *path;
  // Read whole now, before any game's `Start`, which asks it what the game chose (`GetReplayValue`).
  if (const auto path = GetFlagValue(arguments, REPLAY_FLAG)) {
    std::string problem;
    if (options)
      problem = "A replay is played alone, so --replay is not given with --host or --join";
    else if (auto replay = Replay::Load(*path, problem))
      playback = std::make_shared<const Replay>(std::move(*replay));
    if (playback)
      spdlog::info("[Replay] Playing {} ticks from {}", playback->GetLength(), *path);
    else {
      spdlog::error("[Replay] {}", problem);
      Internal(app).SetExitCode(1);
    }
  }
}
void NetworkSystem::Shutdown() {
  End();
  Internal(app).SetNetwork(nullptr);
}
auto NetworkSystem::SetProtocol(const uint32_t value) -> void {
  protocol = value;
}
auto NetworkSystem::SetSeat(const int player, Seat seat) -> void {
  if (player >= 0 && player < static_cast<int>(seats.size()))
    seats[player] = std::move(seat);
}
auto NetworkSystem::SetBot(Bot value) -> void {
  bot = std::move(value);
}
auto NetworkSystem::SetOptions(std::optional<NetworkOptions> value) -> void {
  options = std::move(value);
}
auto NetworkSystem::ShowStatus(const bool value) -> void {
  showStatus = value;
}
auto NetworkSystem::SetReplayValue(std::string name, std::function<int64_t()> get) -> void {
  for (auto &[key, value] : replayValues)
    if (key == name) {
      value = std::move(get);
      return;
    }
  replayValues.emplace_back(std::move(name), std::move(get));
}
auto NetworkSystem::GetReplayValue(const std::string_view name) const -> std::optional<int64_t> {
  return playback ? playback->GetValue(name) : std::nullopt;
}
auto NetworkSystem::IsReplaying() const -> bool {
  return playback != nullptr;
}
auto NetworkSystem::Begin(std::shared_ptr<RollbackGame> rules) -> void {
  End();
  NetplayConfig config;
  config.playback = playback;
  replayEnded = false;
  ++matches;
  // Each match to a file of its own, the first to the name given, so a run of several keeps them all.
  if (!savePath.empty() && rules) {
    auto path = savePath;
    if (matches > 1)
      path.replace_filename(std::format("{}-{}{}", savePath.stem().string(), matches, savePath.extension().string()));
    ReplayHeader header{.protocol = protocol, .tickRate = app.TickRate()};
    for (const auto &[name, get] : replayValues)
      header.values.emplace_back(name, get ? get() : 0);
    rules->Save(header.start);
    auto recorder = std::make_shared<ReplayWriter>();
    if (recorder->Open(path, header)) {
      spdlog::info("[Replay] Saving the match to {}", path.string());
      config.recorder = std::move(recorder);
      recording = path;
    } else
      spdlog::error("[Replay] Could not write {}, so the match is not saved", path.string());
  }
  config.options = options;
  config.rules = std::move(rules);
  config.tickRate = app.TickRate();
  config.protocol = protocol;
  config.seats = seats;
  config.bot = bot;
  // Alone, the second seat is the second local player's while they play here, and its own function
  // otherwise, asked tick by tick, so that a player who joins or leaves mid-match takes the seat or
  // gives it back at once.
  if (!options)
    config.seats[1] = [&app = app, seat = seats[1]](const int64_t tick) {
      if (app.GetLocalPlayers() > 1)
        return app.GetButtons(1);
      return seat ? seat(tick) : ButtonMask{};
    };
  if (!options && botAlone && bot && !config.seats[0])
    config.seats[0] = [bot = bot](const int64_t tick) { return bot(0, tick); };
  netplay = std::make_unique<Netplay>(std::move(config));
}
auto NetworkSystem::End() -> void {
  if (!netplay)
    return;
  // The recorder is the match's, and closes with it, writing what it holds.
  netplay.reset();
  if (!recording.empty())
    spdlog::info("[Replay] Saved the match to {}", recording.string());
  recording.clear();
  // Back to the clock's own pace, which a match that ended while this machine was slowing would
  // otherwise leave it at.
  Internal(app).SetTickScale(1.);
}
auto NetworkSystem::GetNetplay() const -> const Netplay * {
  return netplay.get();
}
auto NetworkSystem::IsActive() const -> bool {
  return netplay != nullptr;
}
auto NetworkSystem::Tick() -> void {
  if (!netplay)
    return;
  netplay->Step(app.GetButtons(), app.TickTime());
  if (netplay->IsOnline())
    Internal(app).SetTickScale(netplay->GetTickScale());
  // A replay played to its end leaves the match where it ended, for whoever is watching, but ends a
  // run that records it: the video is the replay. One the game no longer agrees with is a failure
  // for whatever was waiting on it.
  if (!playback || replayEnded)
    return;
  const auto parted = netplay->GetPhase() == Netplay::Phase::Failed;
  if (!parted && !netplay->IsReplayOver())
    return;
  replayEnded = true;
  if (parted)
    Internal(app).SetExitCode(1);
  else
    spdlog::info("[Replay] Played to the end, {} ticks", netplay->GetTick());
  if (recordingVideo)
    Internal(app).Quit();
}
void NetworkSystem::Update(const float) {
  if (!netplay || !showStatus)
    return;
  const auto lines = netplay->GetStatus();
  const auto alarm = netplay->GetPhase() == Netplay::Phase::Failed;
  auto &overlay = app.GetOverlay();
  // Up from the bottom corner, the last line lowest, where a game's own text at the top is not.
  for (size_t index = 0; index < lines.size(); ++index) {
    const auto up = static_cast<float>(lines.size() - 1 - index);
    const auto red = alarm || lines[index].starts_with("THE GAMES");
    overlay.DrawText(lines[index], {STATUS_MARGIN, -STATUS_MARGIN - STATUS_SPACING * up}, STATUS_SIZE, red ? glm::vec4(1.f, .35f, .3f, 1.f) : glm::vec4(.6f, 1.f, .7f, .9f), TextAnchor::BottomLeft);
  }
}
