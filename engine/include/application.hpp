#pragma once
#include <application_description.hpp>
#include <archetype.hpp>
#include <asset_manager.hpp>
#include <atomic>
#include <camera.hpp>
#include <component_type.hpp>
#include <concepts.hpp>
#include <concepts>
#include <cstddef>
#include <engine_archetypes.hpp>
#include <entity_manager.hpp>
#include <frame_budget.hpp>
#include <gpu_archetype.hpp>
#include <graphics_context.hpp>
#include <id.hpp>
#include <input_manager.hpp>
#include <key.hpp>
#include <kuki_engine_export.h>
#include <memory>
#include <optional>
#include <overlay.hpp>
#include <pick.hpp>
#include <preferences.hpp>
#include <primitive.hpp>
#include <rig.hpp>
#include <settings_menu.hpp>
#include <span>
#include <string_view>
#include <system.hpp>
#include <thread>
#include <tick_clock.hpp>
#include <type_traits>
#include <utility>
#include <vector>
#include <work_queue.hpp>
namespace kuki {
class Scene;
class ApplicationInternal;
class GpuEntities;
class NetworkSystem;
class RenderingSystem;
/// @brief Whether the game is running.
///
/// `Playing` from start to finish, but for while the settings menu is open in a game played alone:
/// then it is `Paused`, and no tick is run. A clock a game keeps in `Update` looks here.
enum class PlayState : uint8_t { Playing,
  Paused };
/// @brief Whether what a binding is registered with, past its name and key, says how a pad works it.
template <typename... Rest>
concept NamesPad = (... || (std::same_as<std::remove_cvref_t<Rest>, GamepadButton> || std::same_as<std::remove_cvref_t<Rest>, KeyboardShortcut>));
/// @brief What a game is given: its time, its input, its assets, its scene, and the few services
/// every game has.
///
/// Kept to what a game calls, and that is a rule rather than a tidying. Everything here is in the
/// installed headers and so is a promise to every game built against a release; what only the
/// engine's own code reaches -- the managers themselves, the window, the graphics context -- is
/// `ApplicationInternal`'s, in a header that is not installed. A method a
/// game has no use for was a second way to do something, or a way past a rule the engine keeps:
/// raw keys past the bindings (every action is a named binding, rebindable), callbacks past the
/// polling (`RegisterInputAction`), an unchecked archetype past the `World` that checks it.
///
/// Entities are made and visited through the game's `World` (`World::Create`, `World::ForEach`,
/// the builder from `World::Game`), which refuses at compile time an archetype the game never
/// declared; the unchecked versions underneath are private, and `World` is let in.
class KUKI_ENGINE_API Application {
public:
  explicit Application(ApplicationDescription);
  virtual ~Application();
  /// @brief Brings the application up, runs frames until `Status` says stop, and takes it down.
  ///
  /// The one lifecycle entry point that is public, because `main` has to call something. The four
  /// hooks it drives are protected -- see the note on `Start`.
  ///
  /// Returns what the process should exit with: nought, unless something run from the command line
  /// said otherwise through `ApplicationInternal::SetExitCode` -- a stress test over its budget,
  /// which a script running it has no other way to be told of.
  auto Run() -> int;
  /// @brief How long the frame being updated took, in seconds. For presentation; rules count ticks.
  auto DeltaTime() const -> float;
  /// @brief Whether the game is running or paused by the settings menu.
  auto GetPlayState() const -> PlayState;
  /// @brief The fixed step: how far through the next tick drawing is, which tick is running, how many
  /// make a second and how long one lasts.
  ///
  /// `System::Tick` is called a whole number of times each frame, for as many
  /// steps of `TickTime` seconds as the frame's time has made due. See `TickClock` for why, and for
  /// what `TickAlpha` is for.
  ///
  /// The rate is sixty until something sets it, and is meant to be set once, before the game is
  /// under way: everything counted in ticks -- a gesture's window, a move's length -- changes
  /// duration when it changes.
  auto TickAlpha() const -> float;
  auto TickIndex() const -> uint64_t;
  auto TickRate() const -> int;
  auto TickTime() const -> float;
  auto SetTickRate(const int) -> void;
  /// @brief Registers a named binding, on the key the player last rebound it to if they did.
  ///
  /// The key given is the default, which the settings menu's reset puts back. A rebinding is kept in
  /// the preferences under `input.` and the name; see `SettingsMenu::SaveBindings`. A default is one
  /// key, and a combination is made of two bindings, one held while the other is pressed: each can then
  /// be rebound on its own, and a pad's buttons combine the same way. The player may still rebind a
  /// binding to a key with Control, Alt or Shift.
  ///
  /// Every game is played from a gamepad as well as from the keyboard, so a default names the pad's
  /// button after the key, rebound and saved on its own as a key is; without one it does not compile.
  /// There are nineteen for a game to give, every `GamepadButton` but Start, which opens the settings,
  /// and Guide, which is the system's, and a button given to a second binding stops the application as
  /// it starts. That bounds the bindings and not what is done with them: a press, a hold, a chord and a
  /// sequence of the same few are each an action of their own (`GestureRecognizer`), and what one does
  /// may depend on the mode the game is in, which is one binding read in both.
  auto RegisterBinding(const std::string &, const Key, const GamepadButton, std::string = "") -> void;
  /// @brief `RegisterBinding` with an alternate default beside the primary, either of which works
  /// the binding, as the arrow keys beside WASD. Each is rebound and saved on its own.
  auto RegisterBinding(const std::string &, const Key, const Key alternate, const GamepadButton, std::string = "") -> void;
  /// @brief Registers a key that is only a quicker way to something a pad reaches otherwise.
  auto RegisterBinding(const std::string &, const Key, const KeyboardShortcut, std::string = "") -> void;
  /// @brief Registers a binding that is also one of the game's buttons, on a rebound key as
  /// `RegisterBinding` is. See `InputManager::RegisterButton`.
  auto RegisterButton(const std::string &, const Key, const GamepadButton, std::string = "") -> int;
  auto RegisterButton(const std::string &, const Key, const Key alternate, const GamepadButton, std::string = "") -> int;
  /// @brief Refuses a binding that a player on a pad could not work.
  template <typename... Rest>
  requires(!NamesPad<Rest...>)
  auto RegisterBinding(const std::string &, const Key, Rest &&...) -> void {
    static_assert(NamesPad<Rest...>, "a binding names no gamepad button: give a GamepadButton after its keys, or KeyboardShortcut if a pad reaches the same thing another way");
  }
  template <typename... Rest>
  requires(!NamesPad<Rest...>)
  auto RegisterButton(const std::string &, const Key, Rest &&...) -> int {
    static_assert(NamesPad<Rest...>, "a button names no gamepad button: give a GamepadButton after its keys");
    return -1;
  }
  /// @brief A second player's keys for a binding, beside the first player's that registering it
  /// named: player 1 is the second player. Their pad's button is the first player's, on their own
  /// pad. A key belongs to one player, so these must be keys the first player's do not use.
  auto SetPlayerKeys(const std::string &, const size_t player, const Key, const std::optional<Key> alternate = {}) -> void;
  /// @brief Whether a player's keys or pad hold a binding, or pressed it this frame; the first
  /// player's unless another is named. A player who has not joined holds nothing.
  auto IsBindingHeld(const std::string &, const size_t player = 0) const -> bool;
  auto IsBindingPressed(const std::string &, const size_t player = 0) const -> bool;
  /// @brief Which registered buttons a player has down for the tick being run, the first player's
  /// unless another is named. See `InputManager::GetButtons`.
  auto GetButtons(const size_t player = 0) const -> uint32_t;
  /// @brief How many are playing on this machine, from one to `ApplicationDescription::localPlayers`.
  ///
  /// The second joins by pressing Start on a pad nobody holds -- once the first is on a pad of their
  /// own or has pressed a key -- or by this, which the controls page and `--players` call. One who
  /// leaves lets go of their pad.
  auto GetLocalPlayers() const -> size_t;
  auto SetLocalPlayers(const size_t) -> void;
  /// @brief Whether a player has a pad in hand: one connected, or where more than one may play, one
  /// they have pressed a button on.
  auto HasGamepad(const size_t player = 0) const -> bool;
  /// @brief Whether a mouse button is down now, went down this frame, or came up this frame.
  ///
  /// Read directly, since a mouse button cannot be rebound. There is no counterpart for keys: a key
  /// is read through the binding it is the default of, which is what lets the player move it.
  auto IsMouseHeld(const MouseButton) const -> bool;
  auto IsMousePressed(const MouseButton) const -> bool;
  auto IsMouseReleased(const MouseButton) const -> bool;
  /// @brief Where the pointer is, in the window's units (`GetWindowSize`). While it is held
  /// (`HoldPointer`), where it was taken, which is where it comes back: what was under it, a hover or
  /// a pick, stays put while the mouse turns a camera.
  auto GetMousePosition() const -> glm::vec2;
  /// @brief How far the mouse moved this frame, in the window's units, right and down positive.
  ///
  /// The way to look around with the mouse, together with `HoldPointer`: a held pointer has no edge
  /// to stop at, so the motion goes on for as long as the mouse does. Nothing while the settings menu
  /// is open, as the game hears no input then.
  auto GetMouseMotion() const -> glm::vec2;
  auto GetScrollOffset() const -> glm::vec2;
  /// @brief Asks for the pointer to be held in the window and hidden for this frame, for looking
  /// around with the mouse or for a drag that must not stop at the edge of the screen.
  ///
  /// Asked for every frame it is wanted, by any system that wants it, and let go of after a frame
  /// nobody asked: a request is state polled once a frame, so two systems never fight over a flag
  /// one set and the other cleared, and a system that stops running cannot leave the pointer held.
  /// The engine lets go of it whenever the settings menu is open or the window is not in front, and
  /// takes it back afterwards, so a game handles neither. Let go of, the pointer reappears where it
  /// was taken.
  ///
  /// The keyboard stays enough on its own: looking with the mouse is a second way.
  auto HoldPointer() -> void;
  /// @brief Whether the pointer is held now: asked for, with the settings menu closed and the window
  /// in front.
  auto IsPointerHeld() const -> bool;
  /// @brief The window's size in the units `GetMousePosition` reports the cursor in, which is what a
  /// cursor position is divided by to say where on the picture it is. Zeroes before there is a window.
  auto GetWindowSize() const -> glm::ivec2;
  /// @brief The size in pixels of what is presented to, which the overlay is laid out in. Zeroes
  /// before there is a surface. Not the window's size: on a scaled display the two differ.
  auto GetSurfaceSize() const -> std::pair<int, int>;
  /// @brief Hands the asset manager something built rather than loaded: a mesh laid out in code,
  /// or a texture generated at run time.
  ///
  /// Made with the id of its name, `MakeAssetID("Box")`, which is what `GetAsset("Box")` and the
  /// builder's `.Mesh("Box")` look for.
  ///
  /// @return Whether it was taken. An asset already known by that id is left alone and refused.
  auto AddAsset(std::unique_ptr<Asset>) -> bool;
  /// @brief Lets go of an asset, in memory and on the GPU, with its pools: for a world made in pieces
  /// around the camera, to drop the piece left behind.
  ///
  /// Refused, with a warning, while anything in the scene uses it, so delete the entities drawn with
  /// it first. An asset of the same name may be added at once. See `AssetManager::Remove`.
  ///
  /// @return Whether it was held and is gone.
  auto RemoveAsset(const AssetID) -> bool;
  /// @brief Loads a file by its path relative to the executable (`model/pawn.glb`), which is its
  /// name: `GetAsset("model/pawn.glb")` finds it. See `AssetManager::Load`.
  template <IsAsset T>
  auto LoadAsset(const std::filesystem::path &) -> AssetID;
  /// @brief Loads a file as `LoadAsset` does, on a worker, so that no frame waits for a large one:
  /// poll `GetAssetState` for it. A model placed before it arrives is not drawn until
  /// it does. See `AssetManager::LoadInBackground`.
  template <IsAsset T>
  auto LoadAssetInBackground(const std::filesystem::path &) -> AssetID;
  auto GetAssetState(const AssetID) const -> AssetState;
  /// @brief Asks for a mesh and its levels, a texture or a model to be copied to the GPU, and says
  /// whether all of it has been: call it each frame until it answers true.
  ///
  /// Whatever is drawn is copied without being asked for, but by the work queue and so a frame or more
  /// after it is first placed, and until then it is not drawn. For changing one thing for another with
  /// nothing between, a stage or a character: prepare the new one, and swap once all of it is there.
  ///
  /// @return True too for an id that names nothing, which there is nothing to wait for.
  auto PrepareAsset(const AssetID) -> bool;
  /// @brief Where to put work that has to be done on the main thread and does not have to be done in
  /// this frame, so that no frame is late for it: see `WorkQueue`. Run at the end of each frame, after
  /// the drawing, so what a step makes is drawn in the next.
  auto GetWorkQueue() -> WorkQueue &;
  auto GetAsset(this auto &self, const AssetID) -> ConstCorrectPointer<decltype(self), Asset>;
  auto GetAsset(this auto &self, const std::string &) -> ConstCorrectPointer<decltype(self), Asset>;
  template <IsAsset T>
  auto GetAsset(const AssetID) -> decltype(auto);
  /// @brief The camera the scene is drawn from: the one the builder made active, or else the
  /// first there is. Null when there is none.
  ///
  /// What it sees is read from it (`Camera::transform`); where it is, is its entity's: move it by
  /// writing the `Transform` of `GetCameraEntity` and calling `MarkTransformDirty`.
  auto GetCamera() -> Camera *;
  auto GetCamera() const -> const Camera *;
  /// @brief The entity of the camera `GetCamera` returns, which places it. Invalid when there is none.
  auto GetCameraEntity() const -> EntityID;
  /// @brief One of the scene's singletons -- `Wind`, `ScreenEffects`, `Sky` and
  /// the rest of what `Component::IsSceneSingleton` names -- or null when the scene has none.
  ///
  /// The whole of what a game wanted a scene for, besides its camera. A component that is not a
  /// singleton is refused at compile time: there may be many, and "any one of them" is not an
  /// answer a game can use. An entity's own component is `GetEntityComponent`, and many are
  /// visited with `World::ForEach`.
  template <IsComponent T>
  auto GetSceneSingleton(this auto &self) -> ConstCorrectPointer<decltype(self), T>;
  template <typename... T>
  auto GetEntityComponent(this auto &, const EntityID) -> decltype(auto);
  /// @brief Flags an entity's transform, and everything below it, for recomputation.
  ///
  /// Call after writing to a transform's position, rotation or scale; the component carries no
  /// dirty bit of its own, so an unannounced change goes unapplied.
  auto MarkTransformDirty(const EntityID) -> void;
  auto IsEntity(const EntityID) const -> bool;
  auto DeleteEntity(const EntityID) -> void;
  auto AddChildEntity(const EntityID, const EntityID) -> bool;
  auto GetEntityParent(const EntityID) const -> EntityID;
  /// @brief Gives an entity of a drawn archetype another mesh or material by moving it to that
  /// pool. See `EntityManager::MoveToPool`.
  auto MoveEntityToPool(const EntityID, const PoolKey &) -> bool;
  auto GetEntityPool(const EntityID) const -> PoolKey;
  /// @brief The rig of a model's root. See `Scene::GetRig`.
  auto GetRig(const EntityID) -> Rig *;
  /// @brief The ray from the active camera through the pointer, or none with no camera or window.
  ///
  /// What it meets is the game's to answer, against its own shapes. See `CameraRay`.
  auto GetPointerRay() const -> std::optional<Ray>;
  /// @brief Asks which entity is drawn under a point in window coordinates (the space
  /// `GetMousePosition` reports in), and returns the request's number for `GetPick` to answer, or
  /// nought where there is no window or renderer to ask.
  ///
  /// Exact where a ray is not: what it finds is what was drawn at that pixel, a detailed or skinned
  /// shape by its own triangles, moved by the wind as it is drawn. It is answered late and without
  /// waiting: the frame being drawn draws the entities' ids into that one pixel, and the pixel is
  /// read once the GPU has finished with it, a few frames on. Nothing is drawn for it on a frame that
  /// asks for no pick. A game that must answer on the frame of the press casts `GetPointerRay` against
  /// its own shapes instead.
  auto RequestPick(const glm::vec2 &) -> uint32_t;
  /// @brief The latest pick to have come back, with the number of the request it answers. Polled:
  /// a pick asked for this frame answers a few frames on. See `RequestPick`.
  auto GetPick() -> Pick;
  /// @brief The network system, if this application has one, and null if it does not.
  ///
  /// Set by the system when it starts and cleared when it shuts down. A game that wants to be played
  /// over a network asks for it and falls back on running its own rules when there is none.
  auto GetNetwork() const -> NetworkSystem *;
  /// @brief Named values this application keeps between runs. See `Preferences`.
  ///
  /// Loaded before `Start` and written back after the systems have shut down, so a system may read
  /// them as it starts and set them as it stops without arranging either itself.
  auto GetPreferences(this auto &self) -> decltype(auto) {
    return (self.preferences);
  }
  /// @brief The settings every game has, which a game adds its own page of entries to. See
  /// `SettingsMenu`.
  auto GetSettingsMenu(this auto &self) -> decltype(auto) {
    return (self.settingsMenu);
  }
  /// @brief The text queued to be drawn over this frame's picture. See `Overlay`.
  auto GetOverlay(this auto &self) -> decltype(auto) {
    return (self.overlay);
  }
  /// @brief Bakes a font for the overlay and registers its atlas as a texture asset.
  ///
  /// Both halves belong together, which is why this is here rather than on `Overlay`: the bake is
  /// the overlay's business and the asset is the manager's, and a caller doing the second by hand
  /// would have to know the name the backends look the atlas up by.
  ///
  /// Nothing is drawn until this succeeds -- `Overlay::DrawText` ignores a request made with no
  /// font, rather than queueing text that could never be set.
  ///
  /// The icons, SVG files the game brings, are baked into the same atlas and written into a string
  /// by their codepoints (`FontIcon`, `EncodeUtf8`).
  auto SetOverlayFont(const std::filesystem::path &, const int = Font::DefaultPixelHeight, const std::span<const FontIcon> = {}) -> bool;
  /// @brief Renames the window.
  ///
  /// Worth having for its own sake, and worth more than usual here: with no text rendering in the
  /// engine, the title bar is the only place a game can put a line of status.
  auto SetWindowTitle(const std::string &) -> void;
protected:
  /// @brief The hooks `Run` drives the application through, for a subclass to fill in.
  ///
  /// Protected rather than public, because nothing holding an `Application` has any business
  /// calling them -- and every system holds one. A system is handed the whole facade by design, so
  /// while these were public one could call `Shutdown` mid-frame or `Update` a second time within
  /// the frame it was called from. Neither is a thing anyone did; both were a thing the type
  /// permitted, and `Run` is the only caller either ever had.
  ///
  /// The access level does not affect overriding.
  ///
  /// `Run` is still public and still reentrant, since `main` has to reach it and C++ has no way to
  /// say "public to `main` alone". A guard on it would close that, and is deliberately not here:
  /// there is one call site in the whole repository, and a flag defending against a caller who does
  /// not exist reads as though one did.
  virtual auto Start() -> void;
  virtual auto Update(const float) -> void;
  virtual auto Shutdown() -> void;
  /// @brief Whether the loop should run another frame.
  virtual auto Status() -> bool;
  /// @brief Acts on the settings menu's input and queues it into the overlay, when it is enabled.
  ///
  /// For `SystemApplication::UpdateSystems` to call after every system has updated and late-updated
  /// and before anything is drawn, so the menu lies over whatever the systems queued.
  ///
  /// This and `SetArchetypes` are protected rather than private with `SystemApplication` a friend,
  /// because befriending it would mean naming its constraint, `IsWorld`, which `world.hpp` declares
  /// after including this header.
  auto UpdateSettingsMenu(const float) -> void;
  /// @brief Replaces the archetypes the scene is made with, and makes it again with them. For
  /// `SystemApplication`, before any entity is made.
  auto SetArchetypes(std::vector<ArchetypeSpec>) -> void;
private:
  /// @brief The engine's own code, through the one door. See `ApplicationInternal`.
  friend class ApplicationInternal;
  /// @brief The menu reaches past the facade: it takes the keyboard, lists and rebinds every binding,
  /// switches the window to fullscreen and sets the renderer's passes -- each a thing the facade
  /// keeps from a game on purpose, and each the whole of what a settings screen is for.
  friend class SettingsMenu;
  /// @brief For the unchecked creation below, which `World` checks before it calls.
  template <IsWorldArchetype...>
  friend struct World;
  GLFWwindow *window{};
  std::unique_ptr<GraphicsContext> graphicsContext;
  ApplicationDescription desc;
  AssetManager assetManager;
  Overlay overlay;
  Preferences preferences;
  InputManager inputManager;
  SettingsMenu settingsMenu;
  std::vector<ArchetypeSpec> archetypes;
  /// @brief The one scene. A game has one world, never switched, loaded or unloaded; it is made
  /// again only when `SetArchetypes` names the game's archetypes, before any entity is. After
  /// `archetypes`, which it is made from.
  std::unique_ptr<Scene> scene;
  /// @brief What is kept here of the entities that live on the GPU.
  std::unique_ptr<GpuEntities> gpuEntities;
  float deltaTime{};
  TickClock tickClock;
  double tickScale{1.};
  NetworkSystem *network{};
  PlayState playState{PlayState::Playing};
  int exitCode{};
  WorkQueue workQueue;
  /// @brief When the frame began, on the queue's clock: after its wait for the display, which is no
  /// part of what it may spend.
  double frameStart{};
  /// @brief What presenting is expected to take, which the queue leaves room for.
  double presentMillis{};
  /// @brief Whether the window, made hidden, has been shown.
  bool shown{};
  /// @brief Whether a system asked for the pointer this frame (`HoldPointer`), and whether it is held.
  bool pointerAsked{};
  bool pointerHeld{};
  uint32_t pickRequests{};
  bool fixedStep{};
  /// @brief Private and virtual: `SystemApplication` says what it is, and only the
  /// engine asks, through `ApplicationInternal`. Overriding does not need access.
  virtual auto GetRenderingSystem() -> RenderingSystem * {
    return nullptr;
  }
  virtual auto StartSystems() -> void {}
  virtual auto PostStartSystems() -> void {}
  virtual auto UpdateSystems(const float) -> void {}
  virtual auto TickSystems() -> void {}
  virtual auto ShutdownSystems() -> void {}
  /// @brief Each system's name and CPU share, in the order they run. See `FRAME_BUDGET_MS`.
  virtual auto GetSystemShares() const -> std::span<const SystemShare> {
    return {};
  }
  /// @brief Makes an entity of an archetype, given as its mask, in the scene, in the pool of
  /// a mesh and a material when one is given, making the pool if it is the first. A pool made this
  /// way is given the mesh's bounds; one made with `CreatePool` first keeps what it was given.
  ///
  /// Unchecked: any mask is taken. `World::Create` is the checked route, and the builder and the
  /// scene loader, which have only a mask, reach these through `ApplicationInternal`.
  auto CreateEntity(const ComponentMask &) -> EntityID;
  auto CreateEntity(const ComponentMask &, const PoolKey &) -> EntityID;
  /// @brief Adds an entity to a GPU archetype's, given as its kernel and its row's bytes. Whether there
  /// was room. Unchecked: `World::Create` is the checked route.
  auto CreateGpuEntity(const GpuKernel &, std::span<const std::byte> row) -> bool;
  /// @brief Makes a pool of a drawn archetype in the scene ahead of its entities. Bounds left
  /// unset are the mesh's. See `PoolSettings`.
  auto CreatePool(const ComponentMask &, const PoolKey &, PoolSettings = {}) -> bool;
  /// @brief Places an asset in the scene: a model, as an entity of the root's archetype with
  /// the model's nodes below it, or a mesh as a `MeshObject`. See `AssetManager::Instantiate`.
  auto InstantiateAsset(const AssetID, const ComponentMask &) -> EntityID;
  auto InstantiateAsset(const std::string &, const ComponentMask &) -> EntityID;
  /// @brief The scene's entities. Out of line, so that this header need not include `scene.hpp`,
  /// which is internal; what a game reaches of the entities is what the templates above and
  /// `World` take from here.
  auto Entities() -> EntityManager *;
  auto Entities() const -> const EntityManager *;
  /// @brief The bounds of what a pool key draws: its mesh's, or empty if the mesh is not loaded.
  auto GetMeshBounds(const PoolKey &) -> BoundingBox;
  /// @brief Makes the window, hidden, and starts creating the graphics device beside it.
  auto CreateWindow() -> bool;
  /// @brief Waits for the device and gives it the window, once the game has been set up.
  auto InitializeGraphics() -> bool;
  /// @brief How long a frame may take to be in time for the display, in milliseconds: the budget, or
  /// the display's refresh where that is shorter, since a frame over it is one the display repeats.
  auto GetFrameLength() const -> double;
  /// @brief Does what of the queue the frame has time left for.
  auto RunWorkQueue() -> void;
  auto GetExePath() -> std::filesystem::path;
  auto PreStart() -> void;
  auto PostStart() -> void;
  auto PreUpdate() -> void;
  auto PostUpdate() -> void;
  auto PreShutdown() -> void;
  auto SetWindowIcon() -> void;
  /// @brief Asks the loop to stop after the current frame. See `ApplicationInternal::Quit`.
  auto Quit() -> void;
  /// @brief Pauses the game or plays it again: the settings menu's, which pauses a game played alone.
  auto SetPlayState(const PlayState) -> void;
  /// @brief Takes the window to borderless fullscreen on the primary monitor, or back to a window.
  auto SetFullscreen(const bool) -> void;
  /// @brief The triggers a player's binding's slots were last saved on, each if it was.
  auto SavedBinding(const std::string &, const size_t player = 0) const -> InputManager::SavedTriggers;
  /// @brief Registers a binding, or a button when `button`, for the first player and with what was
  /// saved for the others, and answers a button's bit.
  auto AddBinding(const std::string &, const InputManager::Triggers &, std::string, const bool button) -> int;
  /// @brief How many may play here: `ApplicationDescription::localPlayers`, at most `InputManager::PLAYERS`.
  auto MaxLocalPlayers() const -> size_t;
  /// @brief A binding's defaults, as the `Register...` overloads name them: no alternate and no
  /// pad's button where they name none.
  static auto DefaultTriggers(const Key, const std::optional<Key> alternate, const std::optional<GamepadButton>) -> InputManager::Triggers;
  /// @brief How many pads GLFW can have connected at once, each in a slot of its own.
  static constexpr size_t PADS = 16;
  /// @brief Each pad's inputs held at the last read, a bit each from `GamepadButton::A`, and the
  /// player who holds it, plus one: nought for a pad nobody holds.
  std::array<uint32_t, PADS> padHeld{};
  std::array<uint8_t, PADS> padOwner{};
  /// @brief Gives a pad nobody holds to a player, on its first press: to the first player playing
  /// here who has none, or, on Start, to a player joining. Answers whether the press was the join,
  /// which goes no further.
  auto ClaimPad(const size_t pad, const uint32_t pressed) -> bool;
  /// @brief The thread GLFW finds the pads on, and whether it has: see `CreateWindow`.
  std::jthread gamepadStart;
  std::atomic<bool> gamepadsReady{};
  /// @brief Reads every gamepad connected and hands what changed since the last read to the input
  /// manager, as presses and releases of the player who holds the pad, through the settings menu as
  /// a key goes. Once a frame, beside the window's events: a pad has no events of its own, only a
  /// state to be asked for.
  ///
  /// Where only one may play, every pad is that player's. Where more may, a pad is nobody's until
  /// pressed (`ClaimPad`), and one pulled out is nobody's again.
  auto PollGamepads() -> void;
  /// @brief Holds or lets go of the pointer as `HoldPointer`, the settings menu and the window's
  /// focus say, which `HoldPointer` and every frame's input call.
  auto ApplyPointerHold(const bool asked) -> void;
  /// @brief A key going down or up: the settings menu's if it keeps it, otherwise the input manager's.
  auto OnKey(const int key, const int action, const int mods) -> void;
  /// @brief The overlay text under a point in window coordinates. See `ApplicationInternal::PickOverlay`.
  auto PickOverlay(const glm::vec2 &) -> int;
  static auto CursorPosCallback(GLFWwindow *, double, double) -> void;
  static auto FramebufferSizeCallback(GLFWwindow *, int, int) -> void;
  static auto KeyCallback(GLFWwindow *, int, int, int, int) -> void;
  static auto MouseButtonCallback(GLFWwindow *, int, int, int) -> void;
  static auto ScrollCallback(GLFWwindow *, double, double) -> void;
  static auto WindowCloseCallback(GLFWwindow *) -> void;
};
auto Application::GetAsset(this auto &self, const AssetID id) -> ConstCorrectPointer<decltype(self), Asset> {
  return self.assetManager.Get(id);
}
auto Application::GetAsset(this auto &self, const std::string &name) -> ConstCorrectPointer<decltype(self), Asset> {
  return self.assetManager.Get(name);
}
template <IsComponent T>
auto Application::GetSceneSingleton(this auto &self) -> ConstCorrectPointer<decltype(self), T> {
  static_assert(Component::IsSceneSingleton(static_cast<ComponentType>(ComponentIdOf<T>)), "GetSceneSingleton: that component is not a scene singleton, so a scene may hold many -- read an entity's with GetEntityComponent, or visit them all with World::ForEach");
  return self.Entities()->template GetAny<T>();
}
template <IsAsset T>
auto Application::GetAsset(const AssetID id) -> decltype(auto) {
  return assetManager.Get<T>(id);
}
template <typename... T>
auto Application::GetEntityComponent(this auto &self, const EntityID id) -> decltype(auto) {
  return self.Entities()->template GetComponent<T...>(id);
}
template <IsAsset T>
auto Application::LoadAsset(const std::filesystem::path &path) -> AssetID {
  return assetManager.Load<T>(path);
}
template <IsAsset T>
auto Application::LoadAssetInBackground(const std::filesystem::path &path) -> AssetID {
  return assetManager.LoadInBackground<T>(path);
}
} // namespace kuki
