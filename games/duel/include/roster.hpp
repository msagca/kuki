#pragma once
#include <array>
#include <glm/ext/vector_float3.hpp>
#include <string>
namespace duel {
/// @brief One of the fighters a player can be.
///
/// Every fighter is the same rig with the same clips under a different mesh -- see
/// `tools/make_fighter.py` -- so the rules are the same whoever is fighting, and who that is is
/// presentation only: two machines that show different fighters play the same game.
struct Character {
  /// @brief The file `make_fighter.py`'s export wrote, without the extension: `aoi` is `aoi.glb`.
  const char *file;
  /// @brief What the settings menu and the log call them. Nothing over the fight names a fighter:
  /// each is told by how they look.
  const char *name;
  /// @brief What a second player who picks the same fighter wears instead, so the two can be told
  /// apart: the jacket, the trousers, the band and the gloves, linear.
  glm::vec3 jacket;
  glm::vec3 trousers;
  glm::vec3 band;
  glm::vec3 gloves;
};
inline constexpr std::array<Character, 6> ROSTER{{
  {"aoi", "Aoi", {.82f, .8f, .74f}, {.1f, .1f, .12f}, {.6f, .04f, .04f}, {.6f, .04f, .04f}},
  {"kaede", "Kaede", {.05f, .3f, .32f}, {.03f, .04f, .05f}, {.95f, .9f, .85f}, {.7f, .7f, .72f}},
  {"goro", "Goro", {.45f, .08f, .05f}, {.05f, .05f, .06f}, {.2f, .3f, .55f}, {.6f, .45f, .12f}},
  {"rin", "Rin", {.82f, .8f, .74f}, {.25f, .2f, .14f}, {.08f, .18f, .4f}, {.75f, .74f, .7f}},
  {"sen", "Sen", {.18f, .32f, .48f}, {.08f, .14f, .24f}, {.62f, .52f, .3f}, {.6f, .38f, .26f}},
  {"jin", "Jin", {.5f, .07f, .06f}, {.08f, .08f, .1f}, {.15f, .15f, .17f}, {.35f, .25f, .15f}},
}};
/// @brief The name a fighter's model is known by, its file's path beside the executable, and that of
/// the recoloured copy a second player who picks the same fighter is dressed in.
inline auto ModelName(const Character &character, const bool alternate = false) -> std::string {
  return alternate ? std::string(character.file) + "_alternate" : "model/" + std::string(character.file) + ".glb";
}
} // namespace duel
