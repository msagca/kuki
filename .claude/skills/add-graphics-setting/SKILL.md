---
name: add-graphics-setting
description: Checklist for adding a graphics setting to Kuki -- the EngineConfig field, its load and save in kuki.config.json, applying it to the renderer, its entry on the settings menu's graphics page, and the RendererCapabilities flag that hides it where the backend cannot act on it. Use whenever an effect becomes something a player can turn down or off.
---

# Add a graphics setting

A graphics setting says how this machine draws, not anything about a game, so it lives in
`EngineConfig` (`kuki.config.json`, under `GetUserDataPath()`) and not in a game's `Preferences`.
The exception is one whose better answer differs between games on one machine, as "Lowest latency"
does: its default is the game's (`ApplicationDescription::lowestLatency`) and the player's choice
is kept in that game's `Preferences` (`SettingsMenu::LowestLatency`).
An effect that is not cheap becomes one (the root `CLAUDE.md`'s "Performance before looks"):
measure it with `KUKI_PROFILE_SCOPE` and give the cost in the commit.

1. `engine/include/engine_config.hpp` -- the field on `EngineConfig`, defaulted to what a capable
   machine should get. A level is an enum (`LightingQuality`), a switch a `bool`.
2. `engine/src/engine_config.cpp` -- `EngineConfig::Load` reads it (a `bool` through the `Flag`
   lambda; an enum by name, so a level added between two others reads back as itself) and
   `EngineConfig::Save` writes it. A missing or malformed value keeps the default.
3. `engine/src/settings_menu.cpp`:
   - `SettingsMenu::ApplyGraphics` puts it into effect -- usually
     `rendering->SetPassEnabled(RenderPass::X, graphics.field)` (a disabled pass is stood down to
     its bypass, not taken out of the graph), or a setter on `RenderingSystem`.
   - `SettingsMenu::SaveGraphics` copies it into the config it reads back, or it is never saved:
     only the fields listed there are written.
   - `SettingsMenu::AddGraphicsEntries` adds its row: `Flag("Label", &EngineConfig::field)` for a
     switch, `AddChoice` for a level, in the order the page should read.
4. `engine/src/graphics_tuning.cpp` -- a rung on `NextTuningStep`'s ladder for each level it can
   be turned down (`DOWN`, placed by how much the eye misses it, the passes it saves beside it),
   and on `UP` if its default is below its highest. Otherwise the first start never turns it down
   on a machine it does not fit; `GraphicsTuning` in the tests walks the whole ladder.
5. If not every backend can act on it, a flag in `RendererCapabilities`
   (`renderer_capabilities.hpp`, false by default), set in `DXRenderer::GetCapabilities`, and
   both the `ApplyGraphics` call and the entry behind `capabilities.<flag>` -- as `volumetrics` is.
   A control that does nothing is worse than none.
6. A new pass behind it follows the `add-render-pass` skill.

Then open the page with `--settings graphics` and the `capture` skill, turn it off and on, and
check `kuki.config.json` holds it after a restart -- beside the executable in the build tree.
