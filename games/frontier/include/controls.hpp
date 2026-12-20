#pragma once
#include <cstddef>
#include <string>
namespace kuki {
class Application;
} // namespace kuki
namespace frontier {
/// @brief The names of the frontier's bindings. Each is rebindable in the settings menu's controls,
/// which is where its keys are listed now instead of along the bottom of the picture.
///
/// The camera and the buildings share the turn keys and the modifier, as they always did: with a
/// building in hand the keys turn it rather than the view. That is one binding read by two systems
/// rather than two bindings, because a key belongs to one binding and two on the same key would take
/// it from each other.
///
/// The keys are laid out as a whole (`games/CLAUDE.md`): the right hand on H, J, K and L moves the map and
/// the keys over them zoom; the left takes buildings in hand, calls people, chooses soldiers and sends
/// them, and turns the view; Space puts down. The mouse alone moves, zooms, turns and places as well.
inline constexpr const char *FORWARD = "Frontier.Forward";
inline constexpr const char *BACK = "Frontier.Back";
inline constexpr const char *LEFT = "Frontier.Left";
inline constexpr const char *RIGHT = "Frontier.Right";
inline constexpr const char *TURN_LEFT = "Frontier.TurnLeft";
inline constexpr const char *TURN_RIGHT = "Frontier.TurnRight";
inline constexpr const char *TILT_UP = "Frontier.TiltUp";
inline constexpr const char *TILT_DOWN = "Frontier.TiltDown";
inline constexpr const char *NEARER = "Frontier.Nearer";
inline constexpr const char *FURTHER = "Frontier.Further";
inline constexpr const char *MODIFIER = "Frontier.Modifier";
inline constexpr const char *NEXT_BUILDING = "Frontier.NextBuilding";
inline constexpr const char *PREVIOUS_BUILDING = "Frontier.PreviousBuilding";
inline constexpr const char *PLACE = "Frontier.Place";
inline constexpr const char *DEMOLISH = "Frontier.Demolish";
inline constexpr const char *CALL_WORKER = "Frontier.CallWorker";
inline constexpr const char *CALL_SOLDIER = "Frontier.CallSoldier";
inline constexpr const char *SELECT = "Frontier.Select";
inline constexpr const char *GO = "Frontier.Go";
inline constexpr const char *LAYER = "Frontier.Layer";
inline constexpr const char *NEW_MAP = "Frontier.NewMap";
inline constexpr const char *TIME = "Frontier.Time";
inline constexpr const char *PATH = "Frontier.Path";
/// @brief How many buildings have a key of their own, along the number row from one to nought and the
/// minus after it.
inline constexpr size_t BUILD_KEYS = 11;
/// @brief The binding that picks up the building at a place in the catalogue.
auto BuildBinding(const size_t) -> std::string;
/// @brief Registers every binding above, and one per building, in the order the controls list them.
///
/// Once, from the game's setup, before any system starts reading them: the list is the game's, not
/// any one system's, and its order is the order a player reads it in.
auto RegisterControls(kuki::Application &) -> void;
} // namespace frontier
