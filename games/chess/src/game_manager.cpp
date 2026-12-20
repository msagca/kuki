#include <algorithm>
#include <application.hpp>
#include <array>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <chess.hpp>
#include <chess_world.hpp>
#include <cmath>
#include <engine_archetypes.hpp>
#include <entity_manager.hpp>
#include <font.hpp>
#include <format>
#include <game_builder.hpp>
#include <game_manager.hpp>
#include <glm/common.hpp>
#include <glm/ext/quaternion_float.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <launch_path.hpp>
#include <limits>
#include <material_asset.hpp>
#include <material_type.hpp>
#include <memory>
#include <mesh.hpp>
#include <mesh_asset.hpp>
#include <optional>
#include <orbit_camera_system.hpp>
#include <overlay.hpp>
#include <particle_emitter.hpp>
#include <particle_presets.hpp>
#include <preferences.hpp>
#include <settings_menu.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>
#include <texture_asset.hpp>
#include <transform.hpp>
#include <tuple>
#include <utility>
#include <vector>
using namespace kuki;
namespace chess {
namespace {
/// @brief What the camera turns about, which is the middle of the board.
constexpr glm::vec3 ORBIT_CENTER{.0f, .0f, .0f};
/// @brief How wide and tall the cursor's bars are, in squares. Thin enough to leave the square's
/// colour to be read, and standing at its edge where no piece does.
constexpr auto CURSOR_WIDTH = .06f;
constexpr auto CURSOR_HEIGHT = .03f;
/// @brief Mesh, footprint and standing height for each kind of piece.
///
/// The meshes are the Blender models staged under `model/`, built to the board's units and standing
/// on their origins, so the radius and height here are the models' own -- read off the exports,
/// and needing to change with them. They bound the piece for `UpdateOcclusion` and nothing else:
/// the drawn size is the model's, at unit scale. Rank still reads as height, king tallest.
struct PieceShape {
  const char *mesh;
  float radius;
  float height;
};
auto ShapeOf(const PieceType type) -> PieceShape {
  switch (type) {
  case PieceType::Pawn:
    return {"pawn", .27f, .6f};
  case PieceType::Knight:
    return {"knight", .3f, .87f};
  case PieceType::Bishop:
    return {"bishop", .29f, .95f};
  case PieceType::Rook:
    return {"rook", .3f, .76f};
  case PieceType::Queen:
    return {"queen", .32f, 1.14f};
  case PieceType::King:
  default:
    return {"king", .33f, 1.36f};
  }
}
/// @brief How far along a ray it first meets an upright cylinder, as a multiple of `ray`, if it does
/// before `last` of them.
///
/// The ray is clipped to the slab of height the cylinder occupies and then tested against its
/// footprint in plan, which is a ray through a disc. Two cheap tests in place of anything that would
/// need the projection: nothing here depends on where the window's edges are, so it holds whatever
/// the camera is doing.
auto Entry(const glm::vec3 &eye, const glm::vec3 &ray, const glm::vec3 &centre, const float radius, const float bottom, const float top, const float last) -> std::optional<float> {
  constexpr auto EPSILON = 1e-6f;
  auto first = .0f;
  auto end = last;
  if (std::abs(ray.y) < EPSILON) {
    if (eye.y < bottom || eye.y > top)
      return std::nullopt;
  } else {
    auto low = (bottom - eye.y) / ray.y;
    auto high = (top - eye.y) / ray.y;
    if (low > high)
      std::swap(low, high);
    first = std::max(first, low);
    end = std::min(end, high);
    if (first > end)
      return std::nullopt;
  }
  const auto offsetX = eye.x - centre.x;
  const auto offsetZ = eye.z - centre.z;
  const auto a = ray.x * ray.x + ray.z * ray.z;
  const auto b = 2.f * (offsetX * ray.x + offsetZ * ray.z);
  const auto c = offsetX * offsetX + offsetZ * offsetZ - radius * radius;
  // A ray straight down the cylinder's own axis has no horizontal extent to solve for, and meets it
  // exactly when the eye is already over the footprint.
  if (a < EPSILON)
    return c <= .0f ? std::optional(first) : std::nullopt;
  const auto discriminant = b * b - 4.f * a * c;
  if (discriminant < .0f)
    return std::nullopt;
  const auto root = std::sqrt(discriminant);
  const auto enter = std::max(first, (-b - root) / (2.f * a));
  if (enter > std::min(end, (-b + root) / (2.f * a)))
    return std::nullopt;
  return enter;
}
/// @brief Whether an upright cylinder stands between the eye and a point.
auto Blocks(const glm::vec3 &eye, const glm::vec3 &target, const glm::vec3 &centre, const float radius, const float bottom, const float top) -> bool {
  return Entry(eye, target - eye, centre, radius, bottom, top, 1.f).has_value();
}
/// @brief The red the squares take when something can be captured there, which a clock that is
/// running out is printed in too.
///
/// Worth knowing when reading the values: a material's albedo is lit and tone mapped before anyone
/// sees it, while overlay colours are written straight onto the finished picture. The same number
/// therefore arrives lighter on the board than it does in the settings' swatches, which is what
/// `Swatch` corrects for.
constexpr glm::vec3 HIGHLIGHT_RED{.66f, .16f, .14f};
/// @brief The green a square showing a legal move is mixed toward, and how far.
///
/// Mixed rather than flat, because a flat green over both shades would say where the piece may go
/// and take the board's pattern away while it said it, which is most of what tells one square from
/// the next. The blue theme's highlighted squares are these, mixed in by `HIGHLIGHT_MIX`.
constexpr glm::vec3 MOVE_GREEN{.24f, .58f, .28f};
constexpr auto HIGHLIGHT_MIX = .7f;
/// @brief The pieces' albedo, white's and black's: their materials', and the dissolving grains'.
constexpr glm::vec3 PIECE_WHITE{.92f, .9f, .86f};
constexpr glm::vec3 PIECE_BLACK{.11f, .11f, .13f};
/// @brief A look for the board: its two shades of square and its frame.
///
/// The settings menu shows each as its name beside a pair of its squares, light then dark.
struct BoardTheme {
  const char *key;
  const char *name;
  glm::vec3 light;
  glm::vec3 dark;
  glm::vec3 frame;
  float roughness;
};
/// @brief The themes on offer, first being the default.
///
/// Blue is the board the game shipped with. Walnut is a club board: maple and walnut, with a frame
/// in the darker wood and a satin finish -- flat colour, the grain left out.
/// Slate is a stone board, cool and polished, and Violet is there for a look none of the others
/// gives. Green, the commonest tournament colour, is missing on purpose: a move is shown by mixing
/// toward green, and on a green board that says nothing.
constexpr BoardTheme THEMES[]{
  {"blue", "Blue", {.78f, .74f, .62f}, {.2f, .3f, .52f}, {.23f, .14f, .08f}, .8f},
  {"walnut", "Walnut", {.8f, .62f, .4f}, {.42f, .24f, .12f}, {.34f, .19f, .09f}, .55f},
  {"slate", "Slate", {.8f, .8f, .78f}, {.3f, .31f, .34f}, {.12f, .12f, .13f}, .35f},
  {"violet", "Violet", {.8f, .76f, .84f}, {.42f, .3f, .55f}, {.18f, .13f, .22f}, .7f},
};
/// @brief Name of a theme's material for one shade of square, plain or highlighted.
///
/// `kind` is empty for the plain square, or `_move` or `_capture`.
auto SquareMaterial(const BoardTheme &theme, const bool light, const std::string_view kind) -> std::string {
  return std::string("square_") + theme.key + (light ? "_light" : "_dark") + std::string(kind);
}
auto FrameMaterial(const BoardTheme &theme) -> std::string {
  return std::string("board_frame_") + theme.key;
}
/// @brief Names of a theme's clock materials: the body in the frame's colour and the screens and the
/// rocker in the light shade, so the clock reads as a piece of the same set. The light shade
/// rather than the dark for the rocker because in some themes the dark square and the frame are
/// near the same colour, and the rocker is the part that has to be seen to move.
auto ClockMaterial(const BoardTheme &theme, const std::string_view part) -> std::string {
  return std::string("clock_") + std::string(part) + "_" + theme.key;
}
/// @brief What the clock's figures are printed in, running and waiting.
///
/// Printed rather than lit: albedo and not emission, like ink on a reflective display. The screens
/// they sit on are the theme's light shade, so these are neutral and read on any of them. Near black
/// for the time that is counting, a mid grey for the one that is waiting -- both times are worth
/// knowing at a glance, and it is the pair being unequal that says whose move it is. The board's
/// capture red, darkened to ink, once a time is low.
constexpr glm::vec3 CLOCK_INK{.02f, .02f, .02f};
constexpr glm::vec3 CLOCK_INK_IDLE{.34f, .34f, .34f};
constexpr glm::vec3 CLOCK_INK_LOW{HIGHLIGHT_RED * .7f};
constexpr glm::vec3 CLOCK_INK_LOW_IDLE{.4f, .24f, .2f};
/// @brief Index into anything kept one per side, White first.
auto SideIndex(const PieceColor color) -> size_t {
  return color == PieceColor::White ? 0 : 1;
}
/// @brief A clock as the characters on its screen, `MM:SS`, rounded up so that it reads 0:00 only
/// once it is spent. The tens of minutes are a space below ten, as a clock's display leaves them.
///
/// Capped at 99:59, which is all five slots can say. The longest control on offer is half an hour,
/// so only an increment collected over a very long game could reach it.
auto ClockGlyphs(const float seconds) -> std::array<char, 5> {
  const auto total = std::min(static_cast<int>(std::ceil(std::max(seconds, .0f))), 99 * 60 + 59);
  const auto minutes = total / 60;
  const auto rest = total % 60;
  return {minutes >= 10 ? static_cast<char>('0' + minutes / 10) : ' ', static_cast<char>('0' + minutes % 10), ':', static_cast<char>('0' + rest / 10), static_cast<char>('0' + rest % 10)};
}
/// @brief Name of the glyph mesh a clock slot shows for a character.
auto GlyphName(const char c) -> std::string {
  return std::string("clock_glyph_") + c;
}
/// @brief Registers a material that draws text cut from the overlay's atlas.
///
/// A cutout rather than a blend. The atlas is white everywhere with the glyph in its alpha, so
/// what is wanted is the ink and nothing else -- and a cutout writes depth and needs no sorting,
/// where a blended quad would have to be drawn after everything opaque.
auto AddTextMaterial(Application &app, const AssetID atlasId, const std::string &name, const glm::vec4 &albedo, const glm::vec3 &emissive) -> AssetID {
  const auto materialId = MakeAssetID(name);
  auto materialAsset = std::make_unique<MaterialAsset>(materialId);
  materialAsset->type = MaterialType::Lit;
  materialAsset->fallback.albedo = albedo;
  materialAsset->fallback.emissive = {emissive, 1.f};
  materialAsset->fallback.metalness = .0f;
  materialAsset->fallback.roughness = .9f;
  materialAsset->fallback.alphaMode = AlphaMode::Mask;
  materialAsset->fallback.alphaCutoff = .5f;
  materialAsset->textures.push_back(atlasId);
  app.AddAsset(std::move(materialAsset));
  return materialId;
}
auto FlagText(const size_t side) -> std::string {
  return side == 0 ? "White is out of time, Black wins" : "Black is out of time, White wins";
}
/// @brief The letter a piece is written with. Pawns are written by their file, so they have none.
auto PieceLetter(const PieceType type) -> const char * {
  switch (type) {
  case PieceType::Knight:
    return "N";
  case PieceType::Bishop:
    return "B";
  case PieceType::Rook:
    return "R";
  case PieceType::Queen:
    return "Q";
  case PieceType::King:
    return "K";
  default:
    return "";
  }
}
auto SquareName(const int square) -> std::string {
  return std::string(1, static_cast<char>('a' + Board::FileOf(square))) + static_cast<char>('1' + Board::RankOf(square));
}
/// @brief A move written the way a game score writes it, read from the position before it is made.
///
/// Before, necessarily: what a move is called depends on what else was legal at the time. A knight
/// written `Nf3` when the other knight could also have reached f3 names neither of them, so the
/// file or the rank it came from has to be added -- and once the move has been applied, the other
/// knight's options are the answer to a different question.
///
/// Check and mate are the other way round and are appended by the caller, since neither is knowable
/// until the move has been made.
auto Notation(const Board &board, const Move &move) -> std::string {
  // The rook tells the sides apart: it starts outside the king on both, so the one that ends up
  // nearer the centre of the board is the short castle.
  if (move.Castle())
    return Board::FileOf(move.rookFrom) > Board::FileOf(move.from) ? "O-O" : "O-O-O";
  const auto piece = board.Get(move.from);
  const auto pawn = piece.type == PieceType::Pawn;
  std::string text = PieceLetter(piece.type);
  if (pawn) {
    // A pawn is named by the file it came from, and only when it takes something.
    if (move.captured >= 0)
      text += static_cast<char>('a' + Board::FileOf(move.from));
  } else {
    auto ambiguous = false;
    auto sharesFile = false;
    auto sharesRank = false;
    for (auto square = 0; square < Board::SquareCount; ++square) {
      if (square == move.from)
        continue;
      const auto other = board.Get(square);
      if (other.type != piece.type || other.color != piece.color || !board.Legal(square, move.to))
        continue;
      ambiguous = true;
      sharesFile = sharesFile || Board::FileOf(square) == Board::FileOf(move.from);
      sharesRank = sharesRank || Board::RankOf(square) == Board::RankOf(move.from);
    }
    // The file where that tells them apart, the rank where it does not, and both where neither
    // does -- which takes three pieces of a kind and is why the last case is not dead code.
    if (ambiguous) {
      if (!sharesFile)
        text += static_cast<char>('a' + Board::FileOf(move.from));
      else if (!sharesRank)
        text += static_cast<char>('1' + Board::RankOf(move.from));
      else
        text += SquareName(move.from);
    }
  }
  if (move.captured >= 0)
    text += 'x';
  text += SquareName(move.to);
  // Always a queen; see `Board`, which does not offer the choice.
  if (move.promotion)
    text += "=Q";
  return text;
}
// Where the corner's text goes, measured against a 1080-line picture, as the engine's own corner
// text is, so it keeps its place and size on the screen at any resolution: in from the bottom-left
// corner as far from either edge, and far enough in to be read without looking away from the
// board, since hard against the corner it is out at the edge of sight.
constexpr auto CORNER_MARGIN = 80.f;
// The move in progress, at the bottom.
constexpr auto TYPED_SIZE = 48.f;
// The last moves above it: smaller, as they are read back rather than watched, and a line apart.
constexpr auto MOVE_SIZE = 32.f;
constexpr auto MOVE_LINE = 40.f;
constexpr auto MOVES_ABOVE_TYPED = 16.f;
// Dark, as the clock's figures are: what lies behind the corner is the pale table, which white text
// vanishes into.
constexpr glm::vec4 CORNER_INK{.1f, .1f, .1f, .85f};
} // namespace
GameManager::GameManager(Application &app)
  : System(std::in_place_type<GameManager>, app) {
  hidden.fill(-1);
}
auto GameManager::PostStart() -> void {
  Begin(app);
}
auto GameManager::Update(const float) -> void {
  // Polled, where it used to be a pair of actions registered on the button: a callback ran in the
  // middle of the input manager's event handling, captured `this`, and had to be unregistered by
  // hand before the system went, or the next click called into a destroyed one. A drag this starts
  // is the orbit camera's, which ends it when the button is up -- so a click begun and let go
  // within one frame is no drag.
  if (app.IsMousePressed(MouseButton::Left))
    OnPress();
  ReadKeys(app);
  Frame(app);
  DrawMoves(app);
  DrawTyped(app);
}
auto GameManager::DrawMoves(Application &application) -> void {
  if (shownMoves == 0 || application.GetSettingsMenu().IsOpen() || plies == 0)
    return;
  const auto [width, height] = application.GetSurfaceSize();
  if (height <= 0)
    return;
  const auto unit = static_cast<float>(height) / 1080.f;
  // Above the line the move in progress takes, whether or not one is being typed, so the list stays
  // where it is when one starts.
  auto bottom = CORNER_MARGIN + TYPED_SIZE + MOVES_ABOVE_TYPED;
  const auto count = static_cast<int>(moves.size());
  const auto shown = static_cast<int>(std::min(shownMoves, moves.size()));
  // The latest first, at the bottom, and each older one a line further up and fainter, so the order
  // reads without the numbers.
  for (auto back = 0; back < shown; ++back, bottom += MOVE_LINE) {
    const auto i = count - 1 - back;
    const auto ply = plies - 1 - back;
    if (ply < 0 || moves[static_cast<size_t>(i)].empty())
      break;
    // `12. Nf3` for White's move and `12... Nc6` for Black's, as a game score numbers them. Short
    // enough to stay in the string's own storage, so a frame that writes them allocates nothing.
    auto line = std::to_string(ply / 2 + 1) + (ply % 2 == 0 ? ". " : "... ") + moves[static_cast<size_t>(i)];
    auto ink = CORNER_INK;
    ink.a *= 1.f - .5f * static_cast<float>(back) / static_cast<float>(shown);
    application.GetOverlay().DrawText(std::move(line), {CORNER_MARGIN * unit, -bottom * unit}, MOVE_SIZE * unit, ink, TextAnchor::BottomLeft);
  }
}
auto GameManager::DrawTyped(Application &application) -> void {
  if (!showTyped || !playable || application.GetSettingsMenu().IsOpen() || (selected < 0 && !fileTyped))
    return;
  const auto [width, height] = application.GetSurfaceSize();
  if (height <= 0)
    return;
  // Short enough to stay in the string's own storage, so a frame that writes it allocates nothing.
  std::string text;
  if (selected >= 0) {
    text += static_cast<char>('a' + Board::FileOf(selected));
    text += static_cast<char>('1' + Board::RankOf(selected));
    text += '-';
  }
  if (fileTyped)
    text += static_cast<char>('a' + Board::FileOf(cursor));
  // In the bottom-left corner (`CORNER_MARGIN`), below the last moves.
  const auto unit = static_cast<float>(height) / 1080.f;
  application.GetOverlay().DrawText(std::move(text), {CORNER_MARGIN * unit, -CORNER_MARGIN * unit}, TYPED_SIZE * unit, CORNER_INK, TextAnchor::BottomLeft);
}
auto GameManager::Shutdown() -> void {
  End(app);
}
auto GameManager::SquareCenter(const int square) -> glm::vec3 {
  const auto file = static_cast<float>(Board::FileOf(square));
  const auto rank = static_cast<float>(Board::RankOf(square));
  // White's home rank sits nearest the camera, which is what makes the board read the way a player
  // expects rather than mirrored.
  return {(file - 3.5f) * SQUARE_SIZE, .0f, (3.5f - rank) * SQUARE_SIZE};
}
auto GameManager::Begin(Application &application) -> void {
  auto *app = GetApp();
  if (!app)
    return;
  LoadSettings(application);
  clocks = {StartSeconds(), StartSeconds()};
  CreateMaterials();
  CreateFrame();
  CreateLabels();
  CreateClock();
  // Before the standing is worked out, which is what starts and stops one of them.
  CreateSparks();
  // Before `Refresh`, which draws the pieces and reads the king's colour off `state`.
  UpdateStanding();
  Refresh();
  // Every action a binding, so the game is played from the keyboard alone and the controls page
  // lists and moves each. The arrows alone step the cursor, as they would on a diagram: the letters
  // are left to name the board's files, so a move can be typed as its squares. Escape is the
  // settings menu's, which is also where quitting is, so putting a piece back is Backspace.
  app->RegisterBinding(CURSOR_UP_BINDING, Key::Up, GamepadButton::Up, "Move the cursor away");
  app->RegisterBinding(CURSOR_DOWN_BINDING, Key::Down, GamepadButton::Down, "Move the cursor nearer");
  app->RegisterBinding(CURSOR_LEFT_BINDING, Key::Left, GamepadButton::Left, "Move the cursor left");
  app->RegisterBinding(CURSOR_RIGHT_BINDING, Key::Right, GamepadButton::Right, "Move the cursor right");
  app->RegisterBinding(CHOOSE_BINDING, Key::Space, Key::Enter, GamepadButton::A, "Pick up the piece under the cursor, or move to it");
  app->RegisterBinding(CANCEL_BINDING, Key::Backspace, GamepadButton::B, "Put the piece back");
  // A square typed as it is written, `a4`: the letters a to h and the digits 1 to 8 are the board's,
  // so nothing else here is on them, and the board turns on the keys marked < and >.
  for (auto i = 0; i < Board::Size; ++i) {
    const auto file = static_cast<char>('a' + i);
    app->RegisterBinding(FILE_BINDINGS[i], static_cast<Key>(std::to_underlying(Key::A) + i), KeyboardShortcut{}, std::format("Type file {}", file));
  }
  for (auto i = 0; i < Board::Size; ++i)
    app->RegisterBinding(RANK_BINDINGS[i], static_cast<Key>(std::to_underlying(Key::Digit1) + i), KeyboardShortcut{}, std::format("Type rank {}", i + 1));
  app->RegisterBinding(TURN_LEFT_BINDING, Key::Comma, GamepadButton::LeftBumper, "Turn the board left");
  app->RegisterBinding(TURN_RIGHT_BINDING, Key::Period, GamepadButton::RightBumper, "Turn the board right");
  app->RegisterBinding(RAISE_BINDING, Key::Z, GamepadButton::RightStickUp, "Look from higher");
  app->RegisterBinding(LOWER_BINDING, Key::X, GamepadButton::RightStickDown, "Look from lower");
  app->RegisterBinding(RESTART_BINDING, Key::R, GamepadButton::Back, "New game");
  // The engine's orbit camera, about the middle of the board, on the drag the board leaves it and
  // on the keys above; its limits are the board's -- never under the table, never straight down.
  if (auto *chess = dynamic_cast<Chess *>(app))
    chess->GetSystem<OrbitCameraSystem>()->Configure({.centre = ORBIT_CENTER}, {.turnLeft = TURN_LEFT_BINDING, .turnRight = TURN_RIGHT_BINDING, .raise = RAISE_BINDING, .lower = LOWER_BINDING});
  AddSettings(application);
  spdlog::info("[Chess] Click a piece to select it, then a green square to move it; red marks a piece it can take; drag anywhere else to turn the board. Or step the cursor with the arrows and press Space, or type a move as its squares, such as e2e4, or as e4 alone when one piece alone can go there");
}
auto GameManager::AddSettings(Application &application) -> void {
  auto &menu = application.GetSettingsMenu();
  std::vector<SettingsOption> themes;
  for (const auto &theme : THEMES)
    // The board's albedo is linear and arrives lit and tone mapped, so the swatches are taken to the
    // display's curve to read as the shade the board is drawn in.
    themes.push_back({theme.name, {DisplayColor(theme.light), DisplayColor(theme.dark)}});
  // A look is not a reason to throw the game away, so it is put on the board as it stands.
  menu.AddChoice(SettingsPage::Game, "Board", std::move(themes), [this] { return themeOption; }, [this](const size_t index) {
    if (index == themeOption)
      return;
    themeOption = index;
    SaveSettings(app);
    ApplyTheme(); });
  // A clock is: a game half played under one control and finished under another was played under
  // neither, so changing it starts again, as choosing it on the board did.
  std::vector<SettingsOption> times;
  for (const auto minutes : TIME_OPTIONS)
    times.push_back({std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes")});
  menu.AddChoice(SettingsPage::Game, "Time control", std::move(times), [this] { return timeOption; }, [this](const size_t index) {
    if (index == timeOption)
      return;
    timeOption = index;
    SaveSettings(app);
    Restart(); });
  std::vector<SettingsOption> increments;
  for (const auto seconds : INCREMENT_OPTIONS)
    increments.push_back({seconds == 0 ? std::string("None") : "+" + std::to_string(seconds) + (seconds == 1 ? " second" : " seconds")});
  menu.AddChoice(SettingsPage::Game, "Increment", std::move(increments), [this] { return incrementOption; }, [this](const size_t index) {
    if (index == incrementOption)
      return;
    incrementOption = index;
    SaveSettings(app);
    Restart(); });
  menu.AddToggle(SettingsPage::Game, "Show typed move", [this] { return showTyped; }, [this](const bool on) {
    showTyped = on;
    SaveSettings(app); });
  // A count rather than a toggle, none to all that are kept: a player who follows the game from the
  // board wants none, one coming back to it a few, and one studying it more.
  menu.AddNumber(SettingsPage::Game, "Last moves shown", {.min = 0.f, .max = static_cast<float>(MOVE_HISTORY), .step = 1.f, .decimals = 0}, [this] { return static_cast<float>(shownMoves); }, [this](const float count) {
    shownMoves = static_cast<size_t>(std::clamp(std::lround(count), 0l, static_cast<long>(MOVE_HISTORY)));
    SaveSettings(app); });
  menu.AddAction(SettingsPage::Game, "New game", [this] { Restart(); });
}
auto GameManager::Frame(Application &application) -> void {
  // Either player's, as turning the board is.
  if (application.IsBindingPressed(RESTART_BINDING) || application.IsBindingPressed(RESTART_BINDING, 1))
    Restart();
  UpdateClocks(application);
  UpdateClock(application);
  UpdateSparks(application);
  // Which pieces are in the way depends on where the camera is and not only on what is selected, so
  // it is re-checked every frame: turning the board takes a piece out of the way as surely as
  // taking it does. Nothing is redrawn unless the answer has actually changed.
  if (UpdateOcclusion())
    RefreshPieces();
}
auto GameManager::StartSeconds() const -> float {
  return static_cast<float>(TIME_OPTIONS[timeOption]) * 60.f;
}
auto GameManager::IncrementSeconds() const -> float {
  return static_cast<float>(INCREMENT_OPTIONS[incrementOption]);
}
auto GameManager::LoadSettings(Application &application) -> void {
  const auto &preferences = application.GetPreferences();
  // Matched by value rather than stored as an index, so that adding a control to either list --
  // or reordering one -- leaves a saved choice meaning what it meant when it was saved.
  const auto minutes = preferences.GetInt(PREF_MINUTES, TIME_OPTIONS[timeOption]);
  const auto increment = preferences.GetInt(PREF_INCREMENT, INCREMENT_OPTIONS[incrementOption]);
  for (size_t i = 0; i < std::size(TIME_OPTIONS); ++i)
    if (TIME_OPTIONS[i] == minutes)
      timeOption = i;
  for (size_t i = 0; i < std::size(INCREMENT_OPTIONS); ++i)
    if (INCREMENT_OPTIONS[i] == increment)
      incrementOption = i;
  const auto theme = preferences.GetString(PREF_THEME, THEMES[themeOption].key);
  for (size_t i = 0; i < std::size(THEMES); ++i)
    if (theme == THEMES[i].key)
      themeOption = i;
  showTyped = preferences.GetBool(PREF_SHOW_TYPED, showTyped);
  shownMoves = static_cast<size_t>(std::clamp(preferences.GetInt(PREF_SHOWN_MOVES, static_cast<int>(shownMoves)), 0, static_cast<int>(MOVE_HISTORY)));
}
auto GameManager::SaveSettings(Application &application) -> void {
  auto &preferences = application.GetPreferences();
  preferences.Set(PREF_MINUTES, TIME_OPTIONS[timeOption]);
  preferences.Set(PREF_INCREMENT, INCREMENT_OPTIONS[incrementOption]);
  preferences.Set(PREF_THEME, std::string(THEMES[themeOption].key));
  preferences.Set(PREF_SHOW_TYPED, showTyped);
  preferences.Set(PREF_SHOWN_MOVES, static_cast<int>(shownMoves));
}
auto GameManager::PushMove(std::string text) -> void {
  // Oldest first, as a game score is written. Shifting a few strings a move is not worth a ring
  // buffer and the index arithmetic that comes with one.
  for (size_t i = 1; i < moves.size(); ++i)
    moves[i - 1] = std::move(moves[i]);
  moves.back() = std::move(text);
  ++plies;
}
auto GameManager::UpdateClocks(Application &application) -> void {
  // Neither clock runs while the game is paused, which it is while the settings are open: time spent
  // choosing a board is not time spent thinking about the position.
  if (!playable || application.GetPlayState() != PlayState::Playing)
    return;
  const auto side = SideIndex(board.ToMove());
  clocks[side] = std::max(clocks[side] - application.DeltaTime(), .0f);
  if (clocks[side] > .0f)
    return;
  flagged = static_cast<int>(side);
  UpdateStanding();
  // Whatever was in hand is put down: the game is over, and a piece left lifted would go on
  // offering moves that can no longer be played.
  Select(-1);
  spdlog::info("[Chess] {}", FlagText(side));
}
auto GameManager::UpdateClock(Application &application) -> void {
  auto *app = GetApp();
  if (!app || !clock)
    return;
  // Asked for only on a frame that changes something. This runs every frame and almost every frame
  // changes nothing -- a reading moves once a second -- and naming the scene is a scene switch.
  const auto Builder = [app] { return ChessWorld::Game(*app); };
  for (size_t side = 0; side < faces.size(); ++side) {
    const auto color = side == 0 ? PieceColor::White : PieceColor::Black;
    // White's half is the model's +x; see `CLOCK_YAW`.
    const auto x = side == 0 ? SCREEN_X : -SCREEN_X;
    // Black while it is counting, and black once more when it is the clock that ran out -- a fallen
    // flag is the one reading worth more attention than the side to move.
    const auto counting = playable ? color == board.ToMove() : flagged == static_cast<int>(side);
    const auto low = clocks[side] <= CLOCK_LOW;
    const std::string_view material = low ? (counting ? "clock_ink_low" : "clock_ink_low_idle") : (counting ? "clock_ink" : "clock_ink_idle");
    const auto restyle = faces[side].material != material;
    faces[side].material = material;
    const auto glyphs = ClockGlyphs(clocks[side]);
    for (size_t slot = 0; slot < CLOCK_SLOTS; ++slot) {
      auto &id = faces[side].slots[slot];
      const auto c = glyphs[slot];
      if (c == ' ') {
        if (id)
          app->DeleteEntity(id);
        id = {};
        faces[side].shown[slot] = c;
        continue;
      }
      if (id && c == faces[side].shown[slot] && !restyle)
        continue;
      faces[side].shown[slot] = c;
      if (id) {
        Builder().Entity<MeshObject>(id).Mesh(GlyphName(c)).Material(std::string(material));
        continue;
      }
      // On the glass, leaning with it. The glyph meshes face +z and the tilt about x lays them on
      // the screen's slope, so each slot is only ever placed along the model's x.
      id = Builder()
             .Entity<EmptyNode>(clock)
             .Child<MeshObject>()
             .Mesh(GlyphName(c))
             .Material(std::string(material))
             .Scale(glyphSize)
             .At({x + slotOffsets[slot], SCREEN_Y, SCREEN_Z})
             .RotateEuler({SCREEN_TILT, .0f, .0f})
             .Id();
    }
  }
  // Down at the end of whoever is waiting: they pressed it to hand the move over, which is what
  // making a move does here. Once the game is over it stays as the last move left it.
  const auto target = board.ToMove() == PieceColor::White ? ROCKER_TILT : -ROCKER_TILT;
  if (rockerAngle == target || !rocker)
    return;
  rockerAngle += (target - rockerAngle) * (1.f - std::exp(-ROCKER_SPEED * application.DeltaTime()));
  if (std::abs(target - rockerAngle) < 1e-3f)
    rockerAngle = target;
  Builder().Entity<MeshObject>(rocker).RotateEuler({.0f, .0f, rockerAngle});
}
auto GameManager::IsPressed(const Application &application, const char *binding) const -> bool {
  const auto side = SideIndex(board.ToMove());
  if (application.GetLocalPlayers() < 2)
    return application.IsBindingPressed(binding);
  return application.IsBindingPressed(binding, side) || (!application.HasGamepad(side) && application.IsBindingPressed(binding));
}
auto GameManager::ReadKeys(Application &application) -> void {
  // A click puts the cursor away: the pointer is pointing, and a frame left on another square would
  // say two things at once.
  // A file typed before it is forgotten with the cursor that showed it.
  if (application.IsMousePressed(MouseButton::Left) && cursorShown) {
    cursorShown = false;
    fileTyped = false;
    PlaceCursor();
  }
  // Up is away from the camera, whichever side of the board it is on: the board axis nearest the
  // way the camera looks along the ground, so the arrows move the cursor the way they point on the
  // screen however the board has been turned.
  const auto *camera = application.GetCamera();
  const auto look = camera ? glm::vec2(ORBIT_CENTER.x - camera->transform.position.x, ORBIT_CENTER.z - camera->transform.position.z) : glm::vec2(.0f, -1.f);
  const auto Step = [](const glm::vec2 along) -> std::pair<int, int> {
    // A file runs along +x and a rank along -z; see `SquareCenter`.
    if (std::abs(along.x) > std::abs(along.y))
      return {along.x > .0f ? 1 : -1, 0};
    return {0, along.y < .0f ? 1 : -1};
  };
  const auto forward = Step(look);
  // The camera's right along the ground, a quarter turn from where it looks.
  const auto right = Step({-look.y, look.x});
  std::pair<int, int> step{};
  const auto Add = [&](const std::pair<int, int> by, const int sign) {
    step.first += by.first * sign;
    step.second += by.second * sign;
  };
  auto moved = false;
  for (const auto &[binding, by, sign] : {std::tuple{CURSOR_UP_BINDING, forward, 1}, std::tuple{CURSOR_DOWN_BINDING, forward, -1}, std::tuple{CURSOR_RIGHT_BINDING, right, 1}, std::tuple{CURSOR_LEFT_BINDING, right, -1}})
    if (IsPressed(application, binding)) {
      // The first press only shows the cursor where it was, so nothing is acted on unseen and the
      // player sees where it starts before it goes anywhere.
      if (cursorShown)
        Add(by, sign);
      moved = true;
    }
  const auto choose = IsPressed(application, CHOOSE_BINDING);
  const auto cancel = IsPressed(application, CANCEL_BINDING);
  // A half-typed square is the board's keys' alone: any other of them starts over, and so does the
  // settings menu, so a player coming back from it is not met by the file they typed before it.
  if (moved || choose || cancel || application.GetSettingsMenu().IsOpen())
    fileTyped = false;
  if (moved || choose) {
    const auto file = std::clamp(Board::FileOf(cursor) + step.first, 0, Board::Size - 1);
    const auto rank = std::clamp(Board::RankOf(cursor) + step.second, 0, Board::Size - 1);
    const auto acting = choose && cursorShown;
    MoveCursor(Board::SquareOf(file, rank));
    if (acting)
      Choose(cursor);
  }
  // The file goes to the cursor at once, which is what shows it typed; the rank after it completes
  // the square and acts on it.
  for (auto file = 0; file < Board::Size; ++file)
    if (IsPressed(application, FILE_BINDINGS[file])) {
      MoveCursor(Board::SquareOf(file, Board::RankOf(cursor)));
      fileTyped = true;
    }
  for (auto rank = 0; rank < Board::Size; ++rank)
    if (IsPressed(application, RANK_BINDINGS[rank])) {
      const auto named = std::exchange(fileTyped, false);
      MoveCursor(Board::SquareOf(Board::FileOf(cursor), rank));
      if (!playable)
        continue;
      // What a move typed short leaves out is filled in when one legal move alone fits the rest,
      // as `Nf3` is read when one knight alone can reach f3. Only the source or the destination's
      // file is ever left out. Never the rank: a file always begins a square, so one acting alone
      // would take a player typing `b1` to pick up another piece and make a move to b6 instead.
      if (named) {
        // Acting at once, unlike the arrows' first press: a typed square is one the player has
        // named, not one they have yet to see. Their own piece is picked up and a move made, as a
        // click there does. With nothing in hand, a square that is neither is a move named by its
        // destination alone, `e4`. With a piece in hand it is a wrong move, which puts the piece
        // back, where a click there would turn the camera and keep it: the next starts afresh.
        if (Choose(cursor))
          continue;
        if (selected >= 0)
          Select(-1);
        else if (const auto move = board.Only(-1, Board::FileOf(cursor), rank); move) {
          MoveCursor(move->to);
          Play(*move);
        }
      } else if (selected >= 0) {
        // A rank with a piece in hand and no file before it: the one move of the piece's to that
        // rank, if it has one. Otherwise only the cursor moves, as it always did.
        if (const auto move = board.Only(selected, -1, rank); move) {
          MoveCursor(move->to);
          Play(*move);
        }
      }
    }
  if (cancel && selected >= 0)
    Select(-1);
}
auto GameManager::MoveCursor(const int square) -> void {
  cursor = square;
  cursorShown = true;
  PlaceCursor();
}
auto GameManager::PlaceCursor() -> void {
  auto *app = GetApp();
  if (!app)
    return;
  auto builder = ChessWorld::Game(*app);
  const auto center = SquareCenter(cursor);
  // Off the board and under the table while hidden, rather than made and destroyed: four entities
  // that keep their ids and their pool.
  const auto y = cursorShown ? CURSOR_HEIGHT * .5f : -10.f;
  constexpr auto EDGE = (SQUARE_SIZE - CURSOR_WIDTH) * .5f;
  const std::array<glm::vec3, 4> offsets{glm::vec3(EDGE, .0f, .0f), glm::vec3(-EDGE, .0f, .0f), glm::vec3(.0f, .0f, EDGE), glm::vec3(.0f, .0f, -EDGE)};
  for (size_t i = 0; i < cursorBars.size(); ++i) {
    const auto along = i < 2 ? glm::vec3(CURSOR_WIDTH, CURSOR_HEIGHT, SQUARE_SIZE) : glm::vec3(SQUARE_SIZE, CURSOR_HEIGHT, CURSOR_WIDTH);
    auto entity = cursorBars[i] ? builder.Entity<MeshObject>(cursorBars[i]) : builder.Entity<MeshObject>().Mesh("Cube").Material("cursor");
    cursorBars[i] = entity.Scale(along).At({center.x + offsets[i].x, y, center.z + offsets[i].z}).Id();
  }
}
auto GameManager::End(Application &application) -> void {
  // Written on the way out as well as on every change, so that a first run leaves a file behind
  // rather than only the runs that touched a setting.
  SaveSettings(application);
}
auto GameManager::Refresh() -> void {
  RefreshSquares();
  RefreshPieces();
}
auto GameManager::RefreshSquares() -> void {
  auto *app = GetApp();
  if (!app)
    return;
  auto builder = ChessWorld::Game(*app);
  for (auto square = 0; square < Board::SquareCount; ++square) {
    const auto light = (Board::FileOf(square) + Board::RankOf(square)) % 2 == 1;
    const auto center = SquareCenter(square);
    // The whole of the legal-move display. Two materials per colour rather than one, because each
    // is the square's own shade with green or red mixed into it: a flat green over both shades
    // would say where the piece may go and take the board's pattern away while it said it, which
    // is most of what tells one square from the next.
    //
    // Red before green, because a square that can be moved to by taking what stands on it has more
    // to say about the piece than about the square -- and for every capture but en passant the two
    // are the same square, so one of them has to win.
    const auto material = SquareMaterial(THEMES[themeOption], light, capturable[square] ? "_capture" : reachable[square] ? "_move"
                                                                                                                         : "");
    // Full width, so a square meets its neighbours rather than floating in a grid of gaps. The
    // slab is positioned by its upper face, since that is the surface everything else stands on.
    squares[square] = (squares[square] ? builder.Entity<MeshObject>(squares[square]) : builder.Entity<MeshObject>())
                        .Mesh("Cube")
                        .Material(material)
                        .Scale({SQUARE_SIZE, SQUARE_HEIGHT, SQUARE_SIZE})
                        .At({center.x, -SQUARE_HEIGHT * .5f, center.z})
                        .Id();
  }
}
auto GameManager::CreateLabels() -> void {
  auto *app = GetApp();
  if (!app || labels)
    return;
  // The overlay's font and the overlay's atlas, rather than a bake of this game's own. `Chess`
  // sets it before the systems post-start, and one atlas can serve both: what the labels need from it
  // is where the glyphs are, which does not depend on whether they are going onto the board or
  // onto the window.
  const auto &font = app->GetOverlay().GetFont();
  const auto atlasId = app->GetOverlay().GetAtlasAssetId();
  if (!font.IsLoaded() || !atlasId)
    return;
  // Off-white and matt, so the labels read as painted onto the frame rather than as another piece.
  const auto materialId = AddTextMaterial(*app, atlasId, "label", {.86f, .84f, .79f, 1.f}, glm::vec3(.0f));
  // Half the board's width, which is where the squares stop and the labels begin.
  constexpr auto EDGE = Board::Size * SQUARE_SIZE * .5f;
  constexpr auto BAND = EDGE + LABEL_MARGIN + LABEL_SIZE * .5f;
  Mesh mesh;
  // Laid out in ems and scaled to world units by the entity, so world measurements are divided on
  // the way in. `y` runs opposite to world `z`, which is what the quarter turn about x below makes
  // of it, and each label is placed by the middle of its ink rather than by its pen: "8" and "a"
  // carry different amounts of it, and lining up the pens leaves them looking misaligned.
  const auto Place = [&](const std::string_view text, const float x, const float z) {
    glm::vec2 min, max;
    if (!font.Bounds(text, min, max))
      return;
    const glm::vec2 center{x / LABEL_SIZE, -z / LABEL_SIZE};
    font.Append(text, mesh, center - (min + max) * .5f);
  };
  for (auto file = 0; file < Board::Size; ++file)
    Place(std::string(1, static_cast<char>('a' + file)), SquareCenter(Board::SquareOf(file, 0)).x, BAND);
  for (auto rank = 0; rank < Board::Size; ++rank)
    Place(std::to_string(rank + 1), -BAND, SquareCenter(Board::SquareOf(0, rank)).z);
  auto meshAsset = std::make_unique<MeshAsset>(MakeAssetID("labels"));
  meshAsset->material = materialId;
  meshAsset->bounds = BoundingBox::Calculate(mesh.vertices);
  meshAsset->mesh = std::move(mesh);
  app->AddAsset(std::move(meshAsset));
  labels = ChessWorld::Game(*app)
             .Entity<MeshObject>()
             .Mesh("labels")
             .Material("label")
             .Scale(LABEL_SIZE)
             // Just above the frame's top face, and a quarter turn about x to lay the
             // glyphs face-up: that turn takes the mesh's +z normal to +y and its +y to -z, so the
             // text both faces the sky and reads from White's side of the board.
             .At({.0f, LABEL_LIFT, .0f})
             .RotateEuler({-90.f, .0f, .0f})
             .Id();
}
auto GameManager::CreateFrame() -> void {
  auto *app = GetApp();
  if (!app || frame)
    return;
  // The frame's top is level with the squares' and its recess is exactly their size and depth, so
  // it is placed at the origin and the squares drop into it as they are.
  frame = ChessWorld::Game(*app).Entity<MeshObject>().Mesh("board").Material(FrameMaterial(THEMES[themeOption])).At({.0f, .0f, .0f}).Id();
}
auto GameManager::CreateMaterials() -> void {
  auto *app = GetApp();
  if (!app)
    return;
  const auto Add = [&](const std::string &name, const glm::vec3 &albedo, const glm::vec3 &emissive, const float roughness, const float alpha = 1.f) {
    // Registered once per run. A second `Start` -- a cloned scene -- finds them already there.
    if (app->GetAsset(name))
      return;
    auto material = std::make_unique<MaterialAsset>(MakeAssetID(name));
    material->type = MaterialType::Lit;
    material->fallback.albedo = {albedo, alpha};
    material->fallback.emissive = {emissive, 1.f};
    material->fallback.metalness = .0f;
    material->fallback.roughness = roughness;
    if (alpha < 1.f)
      material->fallback.alphaMode = AlphaMode::Blend;
    app->AddAsset(std::move(material));
  };
  // The pieces, and what a king turns in check, checkmate and a draw: lit from within a little, so
  // the warning reads on the shaded side of the piece too. A ghost is a piece being dragged away
  // from its square, left there at a third.
  Add("piece_white", PIECE_WHITE, glm::vec3(.0f), .45f);
  Add("piece_black", PIECE_BLACK, glm::vec3(.0f), .35f);
  Add("piece_white_ghost", PIECE_WHITE, glm::vec3(.0f), .45f, .3f);
  Add("piece_black_ghost", PIECE_BLACK, glm::vec3(.0f), .35f, .3f);
  Add("piece_check", {.95f, .52f, .16f}, {.22f, .08f, .0f}, .4f);
  Add("piece_checkmate", {.86f, .2f, .16f}, {.18f, .01f, .01f}, .4f);
  Add("piece_draw", {.88f, .8f, .14f}, {.18f, .15f, .0f}, .4f);
  // The cursor's frame, warm and lit from within so it reads on either shade of every board and on
  // the green and red of a move.
  Add("cursor", {.95f, .82f, .45f}, {.35f, .26f, .08f}, .5f);
  for (const auto &theme : THEMES) {
    for (const auto light : {true, false}) {
      const auto base = light ? theme.light : theme.dark;
      // The faint glow keeps a highlighted square reading as lit on the shaded side of the board.
      // The light shade carries a little more, as it did in the files these replace.
      Add(SquareMaterial(theme, light, ""), base, glm::vec3(.0f), theme.roughness);
      Add(SquareMaterial(theme, light, "_move"), glm::mix(base, MOVE_GREEN, HIGHLIGHT_MIX), light ? glm::vec3(.03f, .1f, .04f) : glm::vec3(.02f, .07f, .03f), .75f);
      Add(SquareMaterial(theme, light, "_capture"), glm::mix(base, HIGHLIGHT_RED, HIGHLIGHT_MIX), light ? glm::vec3(.12f, .01f, .01f) : glm::vec3(.09f, .01f, .01f), .75f);
    }
    Add(FrameMaterial(theme), theme.frame, glm::vec3(.0f), theme.roughness);
    // Smoother than the board, as a moulded case is; the screens most of all, like glass.
    Add(ClockMaterial(theme, "case"), theme.frame, glm::vec3(.0f), .4f);
    Add(ClockMaterial(theme, "screen"), theme.light, glm::vec3(.0f), .25f);
    Add(ClockMaterial(theme, "lever"), theme.light, glm::vec3(.0f), .35f);
  }
}
auto GameManager::ApplyTheme() -> void {
  auto *app = GetApp();
  if (!app)
    return;
  const auto &theme = THEMES[themeOption];
  if (frame)
    ChessWorld::Game(*app).Entity<MeshObject>(frame).Material(FrameMaterial(theme));
  if (clockBody)
    ChessWorld::Game(*app).Entity<MeshObject>(clockBody).Material(ClockMaterial(theme, "case"));
  if (clockScreen)
    ChessWorld::Game(*app).Entity<MeshObject>(clockScreen).Material(ClockMaterial(theme, "screen"));
  if (rocker)
    ChessWorld::Game(*app).Entity<MeshObject>(rocker).Material(ClockMaterial(theme, "lever"));
  RefreshSquares();
}
auto GameManager::CreateClock() -> void {
  auto *app = GetApp();
  if (!app || clock)
    return;
  const auto &font = app->GetOverlay().GetFont();
  const auto atlasId = app->GetOverlay().GetAtlasAssetId();
  // Without the font the screen would be blank, but the clock still stands and its rocker still
  // says whose move it is.
  if (font.IsLoaded() && atlasId) {
    const auto inkId = AddTextMaterial(*app, atlasId, "clock_ink", {CLOCK_INK, 1.f}, glm::vec3(.0f));
    AddTextMaterial(*app, atlasId, "clock_ink_idle", {CLOCK_INK_IDLE, 1.f}, glm::vec3(.0f));
    AddTextMaterial(*app, atlasId, "clock_ink_low", {CLOCK_INK_LOW, 1.f}, glm::vec3(.0f));
    AddTextMaterial(*app, atlasId, "clock_ink_low_idle", {CLOCK_INK_LOW_IDLE, 1.f}, glm::vec3(.0f));
    // Every digit takes the widest digit's cell, as a clock's display does, so a reading never
    // shifts sideways as it counts down. The colon gets its own advance, which is narrower.
    auto digitAdvance = .0f;
    for (auto c = '0'; c <= '9'; ++c)
      digitAdvance = std::max(digitAdvance, font.Measure(std::string(1, c)));
    const auto colonAdvance = font.Measure(":");
    const std::array<float, CLOCK_SLOTS> cells{digitAdvance, digitAdvance, colonAdvance, digitAdvance, digitAdvance};
    auto total = .0f;
    for (const auto cell : cells)
      total += cell;
    if (total > .0f) {
      glyphSize = SCREEN_TEXT_WIDTH / total;
      auto left = -total * .5f;
      for (size_t slot = 0; slot < CLOCK_SLOTS; ++slot) {
        slotOffsets[slot] = (left + cells[slot] * .5f) * glyphSize;
        left += cells[slot];
      }
    }
    // Every digit is centred on the ink of a zero rather than its own, so the figures share a
    // baseline and a cap height the way printed figures do; a 7 centred on itself would sit high.
    // The colon is centred on its own ink, which is what puts it between the figures' middles.
    glm::vec2 zeroMin, zeroMax;
    const auto digitMiddle = font.Bounds("0", zeroMin, zeroMax) ? (zeroMin.y + zeroMax.y) * .5f : .0f;
    for (const auto c : std::string_view("0123456789:")) {
      const std::string text(1, c);
      glm::vec2 min, max;
      if (!font.Bounds(text, min, max))
        continue;
      const auto middle = c == ':' ? (min.y + max.y) * .5f : digitMiddle;
      Mesh mesh;
      font.Append(text, mesh, {-(min.x + max.x) * .5f, -middle});
      auto meshAsset = std::make_unique<MeshAsset>(MakeAssetID(GlyphName(c)));
      meshAsset->material = inkId;
      meshAsset->bounds = BoundingBox::Calculate(mesh.vertices);
      meshAsset->mesh = std::move(mesh);
      const auto bounds = meshAsset->bounds;
      const auto glyph = meshAsset->id;
      app->AddAsset(std::move(meshAsset));
      // Dynamic, in every ink: a digit changes every second the clock runs, and each change would
      // otherwise wind back the probes round the clock for light a digit does not visibly bounce.
      for (const auto *ink : {"clock_ink", "clock_ink_idle", "clock_ink_low", "clock_ink_low_idle"})
        if (const auto *material = app->GetAsset(ink))
          ChessWorld::CreatePool<MeshObject>(*app, {.mesh = glyph, .material = material->id}, {.bounds = bounds, .dynamic = true});
    }
  }
  clock = ChessWorld::Game(*app).Entity<EmptyNode>().At(CLOCK_POSITION).RotateEuler({.0f, CLOCK_YAW, .0f}).Id();
  // Children of the clock, so the model's own coordinates place them -- the numbers in the header
  // are the ones Blender printed, and they hold wherever the clock is put.
  const auto &theme = THEMES[themeOption];
  clockBody = ChessWorld::Game(*app).Entity<EmptyNode>(clock).Child<MeshObject>().Mesh("clock_body").Material(ClockMaterial(theme, "case")).Id();
  clockScreen = ChessWorld::Game(*app).Entity<EmptyNode>(clock).Child<MeshObject>().Mesh("clock_screen").Material(ClockMaterial(theme, "screen")).Id();
  // Placed by its pivot, which is its origin, so leaning it is a rotation and nothing else.
  rocker = ChessWorld::Game(*app).Entity<EmptyNode>(clock).Child<MeshObject>().Mesh("clock_rocker").Material(ClockMaterial(theme, "lever")).At(ROCKER_PIVOT).RotateEuler({.0f, .0f, rockerAngle}).Id();
}
auto GameManager::RefreshPieces() -> void {
  auto *app = GetApp();
  if (!app)
    return;
  auto builder = ChessWorld::Game(*app);
  for (auto square = 0; square < Board::SquareCount; ++square) {
    auto piece = board.Get(square);
    auto lift = selected == square ? SELECT_LIFT : .0f;
    // A capturing piece that has not landed yet is drawn where it came from, still lifted as it was
    // when it was picked up, and the square it is going to is drawn empty. The board says otherwise
    // and is right; this is the picture catching up with it.
    if (arriveTo >= 0 && square == arriveTo)
      piece = {};
    else if (arriveTo >= 0 && square == arriveFrom) {
      piece = board.Get(arriveTo);
      lift = SELECT_LIFT;
    }
    if (!piece.Occupied()) {
      if (pieces[square])
        app->DeleteEntity(pieces[square]);
      pieces[square] = {};
      continue;
    }
    const auto shape = ShapeOf(piece.type);
    const auto center = SquareCenter(square);
    const auto white = piece.color == PieceColor::White;
    // The kings are the only pieces that say anything about themselves, and the only ones with
    // anything left to say: everything about a move is on the squares now.
    //
    // A draw is the one standing both of them report. Check and mate belong to the side facing
    // them -- which is the side to move, since that is whose position `Board::State` describes --
    // but a draw is not something that happened to one player, so colouring one king would be
    // saying it was.
    const auto king = piece.type == PieceType::King;
    const auto facing = king && piece.color == board.ToMove();
    // Ahead of the ghost, because a king with something to report is worth seeing through a piece
    // standing in front of it rather than instead of it.
    const auto *material = king && Drawn(state)                      ? "piece_draw"
                           : facing && state == GameState::Checkmate ? "piece_checkmate"
                           : facing && state == GameState::Check     ? "piece_check"
                           : hidden[square] >= 0                     ? (white ? "piece_white_ghost" : "piece_black_ghost")
                                                                     : (white ? "piece_white" : "piece_black");
    // Every value below is written whether the entity is new or reused. A square a knight has left
    // and a queen has arrived on keeps one entity, and anything not overwritten here would still be
    // the knight's -- so the rotation is set on all of them rather than only where it is wanted.
    pieces[square] = (pieces[square] ? builder.Entity<MeshObject>(pieces[square]) : builder.Entity<MeshObject>())
                       .Mesh(shape.mesh)
                       .Material(material)
                       .Scale(1.f)
                       // Standing on the board's surface, which is what the slabs' upper faces
                       // are, and what each model's origin is the middle of the base of.
                       .At({center.x, lift, center.z})
                       // The models face -z, which is toward Black, so Black's are turned round to
                       // face White. Only the knight and the bishop's mitre show it, but a knight
                       // looking back over its own shoulder is the one thing that would be noticed.
                       .RotateEuler({.0f, white ? .0f : 180.f, .0f})
                       .Id();
  }
}
auto GameManager::Select(const int square) -> void {
  selected = square;
  reachable = {};
  capturable = {};
  if (square >= 0)
    for (const auto &move : board.LegalMoves(square)) {
      // Where the piece may go, which is what a click has to land on to make the move.
      reachable[move.to] = true;
      // The square the taken piece is standing on, which is not the destination for en passant.
      // Marking `to` instead would leave the pawn that is actually in danger looking safe and
      // colour an empty square that no piece is standing on.
      if (move.captured >= 0)
        capturable[move.captured] = true;
    }
  UpdateOcclusion();
  Refresh();
}
auto GameManager::UpdateOcclusion() -> bool {
  std::array<int, Board::SquareCount> next;
  next.fill(-1);
  auto *app = GetApp();
  const auto *camera = app ? app->GetCamera() : nullptr;
  if (camera && playable) {
    // What the next click is trying to reach, and the point on it a click would be aimed at. With a
    // piece selected that is the top of each square it may move to; with none it is this side's own
    // pieces, since one of those hidden behind an enemy piece cannot be picked up at all.
    std::array<glm::vec3, Board::SquareCount> aim{};
    std::array<bool, Board::SquareCount> wanted{};
    for (auto target = 0; target < Board::SquareCount; ++target) {
      const auto centre = SquareCenter(target);
      if (selected >= 0) {
        // The destinations only. The square an en passant capture empties is red but is not
        // somewhere the piece can be put, so nothing is aimed at it.
        if (!reachable[target])
          continue;
        wanted[target] = true;
        aim[target] = centre;
      } else {
        const auto piece = board.Get(target);
        if (!piece.Occupied() || piece.color != board.ToMove())
          continue;
        wanted[target] = true;
        // The middle of the piece rather than the square under it, because the piece is what a
        // click picking it up would be aimed at.
        aim[target] = {centre.x, ShapeOf(piece.type).height * .5f, centre.z};
      }
    }
    for (auto square = 0; square < Board::SquareCount; ++square) {
      const auto piece = board.Get(square);
      // Only the opponent's, and only the ones a click has nothing to say to. One of this side's
      // pieces is worth clicking on its own account, and one that can be taken is a destination.
      if (!piece.Occupied() || piece.color == board.ToMove() || capturable[square])
        continue;
      const auto shape = ShapeOf(piece.type);
      const auto standing = SquareCenter(square);
      auto nearest = std::numeric_limits<float>::max();
      for (auto target = 0; target < Board::SquareCount; ++target) {
        if (!wanted[target] || !Blocks(camera->transform.position, aim[target], standing, shape.radius, .0f, shape.height))
          continue;
        // The nearest of them, because that is the one a click aimed through this piece would have
        // reached first if the piece were not there.
        if (const auto distance = glm::length(aim[target] - camera->transform.position); distance < nearest) {
          nearest = distance;
          next[square] = target;
        }
      }
    }
  }
  if (next == hidden)
    return false;
  hidden = next;
  return true;
}
auto GameManager::SquareUnder(const Ray &ray, bool &onPiece) -> int {
  onPiece = false;
  auto *app = GetApp();
  if (!app)
    return -1;
  // The pieces first, by the cylinders `ShapeOf` bounds them with, stood wherever each is drawn --
  // a selected piece is lifted -- and the nearest one the ray enters is the one under the pointer.
  // A cylinder is a little more than the piece, so a click just off a pawn's shoulder still takes
  // it, which is the generous side to be wrong on.
  auto nearest = std::numeric_limits<float>::max();
  auto square = -1;
  for (auto at = 0; at < Board::SquareCount; ++at) {
    if (!pieces[at])
      continue;
    const auto *world = app->GetEntityComponent<WorldMatrix>(pieces[at]);
    const auto piece = board.Get(at);
    // Drawn on a square the board has already emptied while a capture lands; its shape is the
    // arriving piece's then, and a pawn's is a fair stand-in when neither is known.
    const auto shape = ShapeOf(piece.Occupied() ? piece.type : arriveTo >= 0 ? board.Get(arriveTo).type
                                                                             : PieceType::Pawn);
    if (!world)
      continue;
    const auto standing = glm::vec3(world->matrix[3]);
    if (const auto entry = Entry(ray.origin, ray.direction, standing, shape.radius, standing.y, standing.y + shape.height, nearest); entry && *entry < nearest) {
      nearest = *entry;
      square = at;
    }
  }
  if (square >= 0) {
    onPiece = true;
    return square;
  }
  // Then the board's upper face, which every square shares. The cursor's frame stands inside its
  // square, so a click on it lands on that square too.
  if (ray.direction.y >= .0f || ray.origin.y <= .0f)
    return -1;
  const auto hit = ray.origin + ray.direction * (-ray.origin.y / ray.direction.y);
  const auto file = static_cast<int>(std::floor(hit.x / SQUARE_SIZE + 4.f));
  const auto rank = static_cast<int>(std::floor(4.f - hit.z / SQUARE_SIZE));
  if (file < 0 || file >= Board::Size || rank < 0 || rank >= Board::Size)
    return -1;
  return Board::SquareOf(file, rank);
}
auto GameManager::OnPress() -> void {
  auto *app = GetApp();
  if (!app)
    return;
  const auto ray = app->GetPointerRay();
  auto onPiece = false;
  auto square = ray ? SquareUnder(*ray, onPiece) : -1;
  // A see-through piece does not take the click. It is drawn that way to say the square behind it
  // is reachable, and handing the click on is the other half of saying so -- tested against the
  // piece rather than the square, so the slab it stands on is still its own thing to click.
  if (square >= 0 && onPiece && hidden[square] >= 0)
    square = hidden[square];
  if (Choose(square))
    return;
  // Nothing on the board answers this press, so the camera takes it -- and the selection stays put.
  // Turning the board to look at a move from another angle is not a change of mind about the piece,
  // and the coloured squares are most of what there is to look at while turning it.
  if (auto *chess = dynamic_cast<Chess *>(app))
    chess->GetSystem<OrbitCameraSystem>()->BeginDrag();
}
auto GameManager::Play(const Move &move) -> void {
  // Read before the move, since applying it is what changes whose turn it is. The increment goes to
  // the side that has just moved, which is how an increment works: it pays for the move that was
  // made rather than for the one about to be.
  const auto mover = SideIndex(board.ToMove());
  // Written before the move is made, which is when the position can still say what else was legal.
  // See `Notation`.
  auto text = Notation(board, move);
  // Likewise: once the move is made the piece it took is no longer there to be asked how tall it
  // was. It is cut where it stood -- which for en passant is not the square the move ends on.
  const auto taken = move.captured;
  const auto takenPiece = taken >= 0 ? board.Get(taken) : Piece{};
  board.Apply(move);
  if (taken >= 0) {
    Dissolve(taken, takenPiece);
    Slash(SquareCenter(taken), ShapeOf(takenPiece.type).height);
    // Kept off the square until the grains have left it -- unless the piece taken was not on it,
    // which is en passant, and then there is nothing there to wait for.
    if (taken == move.to) {
      arriveFrom = move.from;
      arriveTo = move.to;
      arriveLeft = ARRIVE_DELAY;
    }
  }
  clocks[mover] += IncrementSeconds();
  // First, because everything below reads what it works out: the check mark on the notation, the
  // king's colour when `Select` redraws, and whether the game is still playable.
  UpdateStanding();
  if (state == GameState::Checkmate)
    text += '#';
  else if (state == GameState::Check)
    text += '+';
  PushMove(std::move(text));
  Select(-1);
}
auto GameManager::Choose(const int square) -> bool {
  if (playable && square >= 0) {
    if (selected >= 0)
      if (const auto move = board.Legal(selected, square); move) {
        Play(*move);
        return true;
      }
    // Not a move, so it is a new selection if it is one of this side's pieces. Selecting only those
    // is what keeps a player from dragging their opponent's pieces about.
    const auto piece = board.Get(square);
    if (piece.Occupied() && piece.color == board.ToMove()) {
      Select(square);
      return true;
    }
  }
  return false;
}
auto GameManager::Restart() -> void {
  board.Reset();
  arriveFrom = -1;
  arriveTo = -1;
  arriveLeft = .0f;
  clocks = {StartSeconds(), StartSeconds()};
  flagged = -1;
  moves = {};
  plies = 0;
  // Before `Select` for the reason given there: the pieces are drawn from `state`, and a new game
  // whose standing still said checkmate would open with a red king.
  UpdateStanding();
  Select(-1);
  spdlog::info("[Chess] New game");
}
auto GameManager::UpdateStanding() -> void {
  state = board.State();
  playable = flagged < 0 && state != GameState::Checkmate && state != GameState::Stalemate;
  // Here because this is the one place the result changes, in either direction: a mate or a fallen
  // flag starts the sparks and a restart stops them, and all three come through this function.
  UpdateVictory();
}
auto GameManager::CreateSparks() -> void {
  auto *app = GetApp();
  if (!app || captureSparks)
    return;
  // Sparks that barely move: the stroke is drawn by where they are put, not by where they go, so
  // they are given just enough speed in every direction to fray its edge as it fades. No gravity,
  // because a line of light that sagged would read as something falling rather than as a cut. Pale
  // and hot, where the burst after it is embers -- steel first and then what the steel struck.
  slashSparks = ChessWorld::Game(*app)
                  .Entity<ParticleObject>()
                  .At({.0f, .0f, .0f})
                  .With<ParticleEmitter>([](ParticleEmitter &emitter) {
                    emitter.capacity = 2048;
                    emitter.rate = .0f;
                    emitter.emitting = false;
                    emitter.lifetime = .4f;
                    emitter.lifetimeVariance = .5f;
                    emitter.speed = .35f;
                    emitter.speedVariance = .8f;
                    emitter.spread = 180.f;
                    emitter.radius = .015f;
                    emitter.gravity = {.0f, .0f, .0f};
                    emitter.drag = 3.f;
                    emitter.startSize = .05f;
                    emitter.startColor = {.9f, .95f, 1.f};
                    emitter.endColor = {.5f, .7f, 1.f};
                    emitter.intensity = 1.5f;
                  })
                  .Id();
  // The engine's own but for how long they take: one grain a slot, each with its own point on the
  // mesh, all born at once. The mesh and the colour are filled in by `Dissolve`, a capture at a time.
  dissolveGrains = ChessWorld::Game(*app)
                     .Entity<ParticleObject>()
                     .At({.0f, .0f, .0f})
                     .With<ParticleEmitter>([](ParticleEmitter &emitter) {
                       emitter = ParticlePresets::Dissolve();
                       emitter.hold = DISSOLVE_HOLD;
                       emitter.lifetime = DISSOLVE_LIFETIME;
                     })
                     .Id();
  // The engine's burst as it comes too: thrown wide and slowed hard, so it opens quickly and then
  // hangs and falls rather than travelling. At the emitter's default drag these cleared the board's
  // edge from a centre square.
  captureSparks = ChessWorld::Game(*app)
                    .Entity<ParticleObject>()
                    .At({.0f, .0f, .0f})
                    .With<ParticleEmitter>([](ParticleEmitter &emitter) {
                      emitter = ParticlePresets::Burst();
                      // Fired when the cut lands, a little way into the second the capture is given.
                      emitter.lifetime = DISSOLVE_HOLD + DISSOLVE_LIFETIME - SLASH_SWEEP - .1f;
                    })
                    .Id();
  // A narrow fountain in gold, steady rather than sudden. Its rate times its lifetime is under the
  // pool, so no spark is cut short by the ring coming back round to it.
  victorySparks = ChessWorld::Game(*app)
                    .Entity<ParticleObject>()
                    .At({.0f, .0f, .0f})
                    .With<ParticleEmitter>([](ParticleEmitter &emitter) {
                      emitter.capacity = 1024;
                      emitter.rate = 420.f;
                      emitter.emitting = false;
                      emitter.lifetime = 1.8f;
                      emitter.speed = 3.6f;
                      emitter.spread = 28.f;
                      emitter.drag = .5f;
                      emitter.startSize = .05f;
                      emitter.startColor = {1.f, .8f, .35f};
                      emitter.endColor = {1.f, .35f, .05f};
                    })
                    .Id();
}
auto GameManager::Burst(const glm::vec3 &position) -> void {
  auto *app = GetApp();
  auto *emitter = app && captureSparks ? app->GetEntityComponent<ParticleEmitter>(captureSparks) : nullptr;
  if (!emitter)
    return;
  ChessWorld::Game(*app).Entity<ParticleObject>(captureSparks).At(position);
  ++emitter->fired;
}
auto GameManager::Dissolve(const int square, const Piece &piece) -> void {
  auto *app = GetApp();
  auto *emitter = app && dissolveGrains ? app->GetEntityComponent<ParticleEmitter>(dissolveGrains) : nullptr;
  const auto mesh = emitter ? app->GetAsset(ShapeOf(piece.type).mesh) : nullptr;
  if (!mesh)
    return;
  const auto white = piece.color == PieceColor::White;
  // Exactly as `RefreshPieces` stands the piece, turn and all, since the grains have to be born
  // where its surface was.
  const auto center = SquareCenter(square);
  ChessWorld::Game(*app).Entity<ParticleObject>(dissolveGrains).At({center.x, .0f, center.z}).RotateEuler({.0f, white ? .0f : 180.f, .0f}).Scale(1.f);
  const auto color = white ? PIECE_WHITE : PIECE_BLACK;
  emitter->mesh = mesh->id;
  emitter->startColor = color;
  emitter->endColor = color;
  ++emitter->fired;
}
auto GameManager::Slash(const glm::vec3 &base, const float height) -> void {
  auto *app = GetApp();
  const auto *camera = app ? app->GetCamera() : nullptr;
  auto *emitter = app && slashSparks ? app->GetEntityComponent<ParticleEmitter>(slashSparks) : nullptr;
  const glm::vec3 middle{base.x, height * .5f, base.z};
  // Without the emitter there is no cut to wait for, and the burst is still worth having.
  if (!emitter || !camera) {
    Burst(middle);
    return;
  }
  // Sideways as the camera sees the piece, flattened onto the board so the stroke stays upright
  // however steeply the camera looks down. A camera directly overhead has no sideways to speak of,
  // and the board's own x will do.
  const glm::vec3 toCamera{camera->transform.position.x - base.x, .0f, camera->transform.position.z - base.z};
  const auto distance = glm::length(toCamera);
  const auto side = distance > 1e-4f ? glm::vec3(toCamera.z, .0f, -toCamera.x) / distance : glm::vec3(1.f, .0f, .0f);
  slashFrom = base + side * .5f + glm::vec3(.0f, height + .2f, .0f);
  slashTo = base - side * .5f + glm::vec3(.0f, .05f, .0f);
  slashBurst = middle;
  // Started, at the top of the line, with a rate of nought. The renderer takes a stopped emitter to
  // have travelled nowhere, so the frame it is started in spawns everything at one point; started
  // a frame early and silent, the sweep's first frame is spread along the line like the rest.
  ChessWorld::Game(*app).Entity<ParticleObject>(slashSparks).At(slashFrom);
  emitter->rate = .0f;
  emitter->emitting = true;
  slashing = true;
  slashTime = -1.f;
}
auto GameManager::UpdateSparks(Application &application) -> void {
  if (slashing) {
    auto *emitter = application.GetEntityComponent<ParticleEmitter>(slashSparks);
    if (!emitter || slashTime >= SLASH_SWEEP) {
      // The far end was reached last frame and has been drawn there, so the cut is made.
      if (emitter)
        emitter->emitting = false;
      slashing = false;
      Burst(slashBurst);
    } else if (slashTime < .0f)
      // A click is answered between frames, and whether this update is the one before the frame
      // that click is first drawn in is not something a game can tell. Waiting one out is what
      // guarantees the renderer has seen the emitter standing at the top of the line.
      slashTime = .0f;
    else {
      slashTime = std::min(slashTime + application.DeltaTime(), SLASH_SWEEP);
      emitter->rate = SLASH_RATE;
      ChessWorld::Game(application).Entity<ParticleObject>(slashSparks).At(glm::mix(slashFrom, slashTo, slashTime / SLASH_SWEEP));
    }
  }
  if (arriveTo < 0)
    return;
  arriveLeft -= application.DeltaTime();
  if (arriveLeft > .0f)
    return;
  arriveFrom = -1;
  arriveTo = -1;
  RefreshPieces();
}
auto GameManager::UpdateVictory() -> void {
  auto *app = GetApp();
  auto *emitter = app && victorySparks ? app->GetEntityComponent<ParticleEmitter>(victorySparks) : nullptr;
  if (!emitter)
    return;
  // Whoever is not the side that ran out of time, or not the side that has been mated -- which is
  // the side to move, since that is whose position `state` describes. A draw has no winner.
  const auto won = flagged >= 0 || state == GameState::Checkmate;
  const auto winner = flagged >= 0 ? (flagged == 0 ? PieceColor::Black : PieceColor::White) : Board::Opponent(board.ToMove());
  emitter->emitting = false;
  if (!won)
    return;
  for (auto square = 0; square < Board::SquareCount; ++square) {
    const auto piece = board.Get(square);
    if (piece.type != PieceType::King || piece.color != winner)
      continue;
    // From the top of the king, so the sparks leave the cross rather than the base.
    const auto center = SquareCenter(square);
    ChessWorld::Game(*app).Entity<ParticleObject>(victorySparks).At({center.x, ShapeOf(PieceType::King).height, center.z});
    emitter->emitting = true;
    return;
  }
}
} // namespace chess
