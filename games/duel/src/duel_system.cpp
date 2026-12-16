#include <algorithm>
#include <animator.hpp>
#include <animator_controller.hpp>
#include <application.hpp>
#include <array>
#include <camera.hpp>
#include <chrono>
#include <cmath>
#include <command_line.hpp>
#include <duel.hpp>
#include <duel_system.hpp>
#include <duel_world.hpp>
#include <entity_manager.hpp>
#include <format>
#include <game_builder.hpp>
#include <glm/common.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>
#include <memory>
#include <model_asset.hpp>
#include <network_system.hpp>
#include <overlay.hpp>
#include <particle_emitter.hpp>
#include <particle_presets.hpp>
#include <rig.hpp>
#include <screen_effects.hpp>
#include <settings_menu.hpp>
#include <skeleton.hpp>
#include <spdlog/spdlog.h>
#include <spring_bones.hpp>
#include <stage_system.hpp>
#include <string>
#include <transform.hpp>
#include <unordered_map>
#include <utility>
#include <vector>
using namespace kuki;
namespace duel {
namespace {
/// How far each figure's head, neck and chest turn to keep the other's head in view, at most, and how
/// quickly that comes and goes -- a share of the way each second.
constexpr float WATCH_LIMIT = 60.f;
constexpr float WATCH_EASE = 8.f;
/// What swings on the fighters (`tools/make_fighter.py`'s `hang`), every fighter's named on every
/// figure: a model without a chain has nothing it names, and swings nothing for it. Each is
/// weighed by what it is -- a heavy ponytail slow to follow and slow to settle, a headband's light
/// ends quick to both, a beard held near the shape it was given.
const std::array SPRING_CHAINS{
    SpringChain{.bone = "Ponytail1", .stiffness = .06f, .drag = .12f, .gravity = 3.f, .radius = .03f},
    SpringChain{.bone = "BandL1", .stiffness = .12f, .drag = .1f, .gravity = 2.f, .radius = .01f},
    SpringChain{.bone = "BandR1", .stiffness = .12f, .drag = .1f, .gravity = 2.f, .radius = .01f},
    SpringChain{.bone = "TailA1", .stiffness = .1f, .drag = .15f, .gravity = 4.f, .radius = .015f},
    SpringChain{.bone = "TailB1", .stiffness = .1f, .drag = .15f, .gravity = 4.f, .radius = .015f},
    SpringChain{.bone = "Scarf1", .stiffness = .05f, .drag = .1f, .gravity = 3.f, .radius = .015f},
    SpringChain{.bone = "Beard1", .stiffness = .2f, .drag = .25f, .gravity = 3.f, .radius = .01f},
};
/// The skull and the chest, which hair and a scarf swing round and not through. In the model's own
/// axes, up and back from each bone's joint, which the script puts at the base of the skull and
/// at the bottom of the ribs.
const std::array SPRING_COLLIDERS{
    SpringCollider{.bone = "Head", .offset = {.0f, .11f, .0f}, .radius = .1f},
    SpringCollider{.bone = "Chest", .offset = {.0f, .02f, .0f}, .radius = .12f},
};
static_assert(SPRING_CHAINS.size() <= MAX_SPRING_CHAINS && SPRING_COLLIDERS.size() <= MAX_SPRING_COLLIDERS, "an animator holds no more chains and colliders than that");
/// The id of the one controller every figure in the scene shares: the moves are the same for all.
const auto CONTROLLER = MakeAssetID("Duel States");
/// How the camera follows: how far back it stands with the figures together and how much further
/// for every unit between them, the nearest and furthest it will go, and how quickly it gets there
/// -- a share of the way each second.
constexpr float CAMERA_BASE = 4.4f;
constexpr float CAMERA_SPREAD = .62f;
constexpr float CAMERA_NEAREST = 5.4f;
constexpr float CAMERA_FURTHEST = 9.f;
constexpr float CAMERA_EASE = 4.5f;
/// How long a blow shows on the picture, in seconds, and how hard it shakes the camera at the start.
constexpr float HIT_LENGTH = .55f;
constexpr float HIT_SHAKE = .07f;
/// Blows a bar lasts before it fills again. The rules keep no health and end no match, so the bars
/// are a way of reading the count of blows and nothing the game decides by.
constexpr int BAR_HITS = 10;
/// How many changes of buttons a saved match makes room for at its start: one every tick for nine
/// minutes, half a megabyte.
constexpr size_t RECORD_ROOM = 32768;
} // namespace
DuelSystem::DuelSystem(Application &app)
  : System(std::in_place_type<DuelSystem>, app) {}
auto DuelSystem::Start() -> void {
  const auto arguments = GetCommandLineArguments();
  if (const auto path = GetFlagValue(arguments, SAVE_REPLAY_FLAG))
    savePath = *path;
  if (const auto path = GetFlagValue(arguments, REPLAY_FLAG)) {
    std::string error;
    playback = MatchRecord::Load(*path, error);
    if (playback)
      spdlog::info("[Duel] Playing {} again, {} ticks long", *path, playback->length);
    else
      spdlog::error("[Duel] {} cannot be played again, so this is a match of its own: {}", *path, error);
  }
}
auto DuelSystem::GetPlayback() const -> const MatchRecord * {
  return playback ? &*playback : nullptr;
}
auto DuelSystem::PostStart() -> void {
  // The order is the order of the bits, and the names below it are the same buttons in the same
  // order under the short names the gestures are written with.
  //
  // On the keys the hands rest on: the right hand's H and L step as they move in vim, and the left's
  // D, F and S punch, kick and guard. J and K, between H and L, go down and up as they do in vim.
  app.RegisterButton("Duel.Left", Key::H, GamepadButton::Left, "Step left");
  app.RegisterButton("Duel.Right", Key::L, GamepadButton::Right, "Step right");
  app.RegisterButton("Duel.Punch", Key::D, GamepadButton::X, "Punch");
  app.RegisterButton("Duel.Kick", Key::F, GamepadButton::A, "Kick");
  app.RegisterButton("Duel.Guard", Key::S, GamepadButton::RightTrigger, "Hold up the guard");
  app.RegisterButton("Duel.Jump", Key::K, GamepadButton::Up, "Jump");
  app.RegisterButton("Duel.Crouch", Key::J, GamepadButton::Down, "Crouch");
  // Away from the fight's keys, under the left hand. See `ChangeFighter`.
  app.RegisterBinding(PREVIOUS_FIGHTER_BINDING, Key::Q, GamepadButton::LeftBumper, "Previous fighter");
  app.RegisterBinding(NEXT_FIGHTER_BINDING, Key::E, GamepadButton::RightBumper, "Next fighter");
  // A second player on the same keyboard steps, jumps and crouches on the arrows under their left
  // hand, and fights on the keypad under their right, where none of the first player's keys are.
  app.SetPlayerKeys("Duel.Left", 1, Key::Left);
  app.SetPlayerKeys("Duel.Right", 1, Key::Right);
  app.SetPlayerKeys("Duel.Punch", 1, Key::Keypad1);
  app.SetPlayerKeys("Duel.Kick", 1, Key::Keypad2);
  app.SetPlayerKeys("Duel.Guard", 1, Key::Keypad3);
  app.SetPlayerKeys("Duel.Jump", 1, Key::Up);
  app.SetPlayerKeys("Duel.Crouch", 1, Key::Down);
  app.SetPlayerKeys(PREVIOUS_FIGHTER_BINDING, 1, Key::Keypad4);
  app.SetPlayerKeys(NEXT_FIGHTER_BINDING, 1, Key::Keypad6);
  // Presentation only, so carried into every match. See `StartFight`. The flags are for a run, and
  // win over what was saved without overwriting it.
  const auto &preferences = app.GetPreferences();
  watching = preferences.GetBool(PREF_WATCH, true) && !HasFlag(GetCommandLineArguments(), NO_IK_FLAG);
  flashing = preferences.GetBool(PREF_FLASH, true) && !HasFlag(GetCommandLineArguments(), NO_FLASH_FLAG);
  opponent = std::min<size_t>(static_cast<size_t>(std::max(0, preferences.GetInt(PREF_OPPONENT, 1))), REACTIONS.size() - 1);
  spdlog::info("[Duel] Inverse kinematics {}", watching ? "on" : "off");
  if (auto *network = app.GetNetwork(); network) {
    network->SetProtocol(PROTOCOL);
    network->SetBot(ScriptedButtons);
  }
  sparks = DuelWorld::Game(app)
             .Entity<ParticleObject>()
             .With<ParticleEmitter>([](ParticleEmitter &emitter) {
               // Streaks rather than dots, the way a cel draws sparks: each is smeared along the
               // way it flies, and hot enough to bloom.
               emitter = ParticlePresets::Burst();
               emitter.burst = 110;
               emitter.speed = 5.f;
               emitter.speedVariance = .6f;
               emitter.spread = 80.f;
               emitter.lifetime = .45f;
               emitter.drag = 3.f;
               emitter.gravity = {.0f, -4.f, .0f};
               emitter.facing = ParticleFacing::Velocity;
               emitter.stretch = .035f;
               emitter.startSize = .03f;
               emitter.endSize = .01f;
               emitter.startColor = {1.f, .9f, .6f};
               emitter.endColor = {1.f, .35f, .1f};
               emitter.intensity = 9.f;
             })
             .Id();
  shockwave = DuelWorld::Game(app)
                .Entity<ParticleObject>()
                .With<ParticleEmitter>([](ParticleEmitter &ring) {
                  ring.capacity = 8;
                  ring.emitting = false;
                  ring.burst = 2;
                  ring.radius = .0f;
                  ring.speed = .0f;
                  ring.gravity = {};
                  ring.lifetime = .22f;
                  ring.lifetimeVariance = .3f;
                  ring.sprite = ParticleSprite::Ring;
                  ring.startSize = .2f;
                  ring.endSize = 1.9f;
                  ring.startColor = {1.f, .95f, .85f};
                  ring.endColor = {1.f, .7f, .4f};
                  ring.intensity = 5.f;
                })
                .Id();
  dust = DuelWorld::Game(app)
           .Entity<ParticleObject>()
           .With<ParticleEmitter>([](ParticleEmitter &puff) {
             puff.capacity = 256;
             puff.emitting = false;
             puff.burst = 18;
             puff.radius = .15f;
             puff.speed = 1.1f;
             puff.speedVariance = .6f;
             puff.spread = 85.f;
             puff.gravity = {.0f, .3f, .0f};
             puff.drag = 3.f;
             puff.turbulence = .8f;
             puff.lifetime = .9f;
             puff.blend = ParticleBlend::Alpha;
             puff.opacity = .35f;
             puff.startSize = .18f;
             puff.endSize = .7f;
             puff.startColor = {.5f, .48f, .46f};
             puff.endColor = {.4f, .38f, .37f};
             puff.intensity = 1.f;
           })
           .Id();
  AddSettings();
  spdlog::info("[Duel] H and L step, D punches, F kicks, S held guards, L twice lunges, and Left and Right change the fighter; Escape opens the settings");
  auto seed = static_cast<uint64_t>(std::chrono::system_clock::now().time_since_epoch().count());
  if (const auto value = GetFlagValue(GetCommandLineArguments(), SEED_FLAG))
    try {
      seed = std::stoull(*value);
    } catch (const std::exception &) {
      spdlog::warn("[Duel] --seed wants a number, not {}", *value);
    }
  random = Random(seed);
  picks[0] = random.Below(static_cast<uint32_t>(ROSTER.size()));
  picks[1] = DrawOpponent(picks[0]);
  // A match played again is played alone, by the two it was fought by.
  if (playback) {
    for (auto player = 0; player < DuelSim::PLAYERS; ++player)
      if (playback->fighters[player] < ROSTER.size())
        picks[player] = playback->fighters[player];
    if (auto *network = app.GetNetwork())
      network->SetOptions(std::nullopt);
  }
  wanted = picks;
  // The two the match opens with are waited for, about 8 ms each on the reference machine, and the
  // rest are not: a worker reads them while the first frames are drawn. See `TakeInFighters`.
  for (const auto pick : picks)
    if (app.LoadAsset<ModelAsset>(ModelName(ROSTER[pick])))
      DressFighter(pick);
  for (const auto &character : ROSTER)
    app.LoadAssetInBackground<ModelAsset>(ModelName(character));
  StartFight();
}
auto DuelSystem::DressFighter(const size_t index) -> void {
  const auto &character = ROSTER[index];
  auto *model = app.GetAsset<ModelAsset>(MakeAssetID(ModelName(character)));
  if (!model)
    return;
  // Drawn as a cel, in the bands the scene's `Stylization` gives, whatever the stage behind is.
  for (auto &material : model->materials)
    material.fallback.toon = 1.f;
  // A copy under an id of its own, so the renderer keeps its materials apart. A second load of the
  // file would not do -- the asset manager hands back the first for the same path -- and a copy
  // shares nothing that one of the two could change under the other.
  auto alternate = std::make_unique<ModelAsset>(MakeAssetID(ModelName(character, true)));
  alternate->materials = model->materials;
  alternate->meshes = model->meshes;
  alternate->nodes = model->nodes;
  alternate->animations = model->animations;
  // The materials are called `<Fighter>_<Part>`, and it is the part that says what to wear.
  const std::unordered_map<std::string, glm::vec3> colours{{"Jacket", character.jacket}, {"Trousers", character.trousers}, {"Band", character.band}, {"Gloves", character.gloves}};
  for (auto &material : alternate->materials) {
    material.resourceId = {};
    const auto part = material.name.substr(material.name.rfind('_') + 1);
    if (const auto it = colours.find(part); it != colours.end())
      material.fallback.albedo = glm::vec4(it->second, 1.f);
  }
  app.AddAsset(std::move(alternate));
  dressed[index] = true;
}
auto DuelSystem::TakeInFighters() -> void {
  for (size_t index = 0; index < ROSTER.size(); ++index) {
    if (ready[index])
      continue;
    const auto model = MakeAssetID(ModelName(ROSTER[index]));
    if (dressed[index]) {
      // Both asked for, whichever is there first: two players may pick the same fighter.
      const auto own = app.PrepareAsset(model);
      const auto alternate = app.PrepareAsset(MakeAssetID(ModelName(ROSTER[index], true)));
      ready[index] = own && alternate;
    } else if (!dressing[index] && app.GetAssetState(model) == AssetState::Ready) {
      dressing[index] = true;
      app.GetWorkQueue().Add("fighter", [this, index] {
        DressFighter(index);
        return true;
      });
    }
  }
}
auto DuelSystem::DrawOpponent(const size_t pick) -> size_t {
  const auto count = ROSTER.size();
  return (pick + 1 + random.Below(static_cast<uint32_t>(count - 1))) % count;
}
auto DuelSystem::LocalPlayer() const -> int {
  const auto *network = app.GetNetwork();
  const auto *netplay = network ? network->GetNetplay() : nullptr;
  return netplay ? netplay->GetLocalPlayer() : 0;
}
auto DuelSystem::AddSettings() -> void {
  auto &menu = app.GetSettingsMenu();
  std::vector<SettingsOption> fighters;
  for (const auto &character : ROSTER)
    fighters.push_back({character.name});
  menu.AddChoice(SettingsPage::Game, "Fighter", std::move(fighters), [this] { return wanted[LocalPlayer()]; }, [this](const size_t index) { wanted[LocalPlayer()] = index; });
  // Over a network this opens the connection again, which is the way back into a match that was
  // lost, and the other player keeps their fighter, as a second player here does. Alone it is
  // another opponent.
  menu.AddAction(SettingsPage::Game, "New match", [this] {
    const auto *network = app.GetNetwork();
    const auto *netplay = network ? network->GetNetplay() : nullptr;
    if ((!netplay || !netplay->IsOnline()) && app.GetLocalPlayers() < 2)
      wanted[1] = DrawOpponent(wanted[0]);
    matchPending = true; });
  // How quick the unattended player is to see a blow coming, which is most of how hard it is to beat.
  // From the next match: it is part of the rules' state, which a match does not change outside its
  // ticks, or two machines playing it would no longer agree on it.
  std::vector<SettingsOption> opponents;
  for (const auto *name : OPPONENTS)
    opponents.push_back({name});
  menu.AddChoice(SettingsPage::Game, "Opponent", std::move(opponents), [this] { return opponent; }, [this](const size_t index) {
    opponent = std::min(index, REACTIONS.size() - 1);
    app.GetPreferences().Set(PREF_OPPONENT, static_cast<int>(opponent)); });
  menu.AddToggle(SettingsPage::Game, "Fighters watch each other", [this] { return watching; }, [this](const bool value) {
    watching = value;
    app.GetPreferences().Set(PREF_WATCH, value);
    ApplyWatching(); });
  // Said as what it does for the player, which is the same thing `--no-flash` is for.
  menu.AddToggle(SettingsPage::Game, "Screen flashes", [this] { return flashing; }, [this](const bool value) {
    flashing = value;
    app.GetPreferences().Set(PREF_FLASH, value); });
}
auto DuelSystem::ApplyWatching() -> void {
  for (auto index = 0; index < DuelSim::PLAYERS; ++index) {
    auto *animator = GetAnimator(index);
    if (!animator)
      continue;
    auto *watch = FindGoal(*animator, "watch");
    // Carried over from the figure this one replaced, and watching a head that may be gone.
    if (watching && watch)
      watch->target = FindBone(1 - index, "Head");
    else if (watching)
      animator->ik.push_back({.name = "watch", .kind = IKKind::Aim, .bone = "Head", .target = FindBone(1 - index, "Head"), .chain = 3, .limit = WATCH_LIMIT});
    else if (watch)
      animator->ik.erase_if([](const IKGoal &goal) { return goal.name == "watch"; });
  }
}
auto DuelSystem::SaveMatch() -> void {
  if (!record || record->length == 0)
    return;
  // Over a network the ticks after the last both machines have settled may yet be run again, and are
  // left out: what is saved is what both would save.
  const auto *network = app.GetNetwork();
  const auto *netplay = network ? network->GetNetplay() : nullptr;
  if (const auto *session = netplay && netplay->IsOnline() ? netplay->GetSession() : nullptr)
    record->length = std::min(record->length, session->GetConfirmedTick() + 1);
  auto path = savePath;
  if (++matches > 1)
    path.replace_filename(std::format("{}-{}{}", savePath.stem().string(), matches, savePath.extension().string()));
  if (record->Save(path))
    spdlog::info("[Duel] Saved the match, {} ticks long, to {}", record->length, path.string());
  else
    spdlog::error("[Duel] The match could not be saved to {}", path.string());
  record.reset();
}
auto DuelSystem::Shutdown() -> void {
  SaveMatch();
  if (auto *network = app.GetNetwork(); network)
    network->End();
}
auto DuelSystem::Spawn(const int index, const size_t character, const bool alternate) -> EntityID {
  // As a figure and not as a plain model: the seat is what the rest of this finds it by, and it is
  // part of what the entity is made of rather than something added once it is placed.
  const auto entity = DuelWorld::Instantiate<Figure>(app, ModelName(ROSTER[character], alternate));
  if (auto *seat = DuelWorld::Get<Seat>(app, entity); seat)
    seat->player = index;
  auto *animator = DuelWorld::Get<Animator>(app, entity);
  if (!animator || !animator->modelAssetId) {
    spdlog::warn("[Duel] {} has no animator, so they will stand still", ROSTER[character].name);
    return entity;
  }
  // The scene's animator is stepped by the animation system and then made to agree with the rules
  // each tick. It needs the same states to be able to, and the same root, so that the pose does not
  // carry the travel the rules have already taken: the same controller as the rules make for
  // themselves, made once and shared by every figure.
  if (!app.GetAsset(CONTROLLER))
    app.AddAsset(std::make_unique<AnimatorController>(DuelController(CONTROLLER)));
  animator->controller = CONTROLLER;
  for (const auto &chain : SPRING_CHAINS)
    animator->springs.push_back(chain);
  for (const auto &collider : SPRING_COLLIDERS)
    animator->colliders.push_back(collider);
  return entity;
}
auto DuelSystem::PlaceFigures() -> void {
  std::array<EntityID, DuelSim::PLAYERS> before{};
  ForEachFigure([&](const int player, const EntityID id, Animator &, Transform &) {
    before[player] = id;
  });
  for (auto index = 0; index < DuelSim::PLAYERS; ++index) {
    // The second in the other colours if both play the same fighter.
    const auto figure = Spawn(index, picks[index], index == 1 && picks[1] == picks[0]);
    if (!before[index])
      continue;
    CarryPose(before[index], figure);
    app.DeleteEntity(before[index]);
  }
  // `--no-ik` leaves the figures as their clips pose them, so that this and the network can each be
  // tried with and without the other. It is presentation only: the rules never read a goal, so what
  // it changes is what is seen and not what happens, which a match over a network can check by two
  // machines agreeing whether or not they both have it.
  //
  // Each keeps its eyes on the other: the head and the chest share a turn towards the other's
  // head, so that the face follows a duck or a lunge and does not stare at where it was.
  ApplyWatching();
}
auto DuelSystem::CarryPose(const EntityID from, const EntityID to) -> void {
  const auto *source = DuelWorld::Get<Animator>(app, from);
  auto *target = DuelWorld::Get<Animator>(app, to);
  const auto *sourceModel = source ? app.GetAsset<ModelAsset>(source->modelAssetId) : nullptr;
  const auto *targetModel = target ? app.GetAsset<ModelAsset>(target->modelAssetId) : nullptr;
  const auto *sourceRig = app.GetRig(from);
  auto *targetRig = app.GetRig(to);
  if (!sourceModel || !targetModel || !sourceRig || !targetRig)
    return;
  // The state, how far into it and any fade under way, but on its own model.
  const auto model = target->modelAssetId;
  *target = *source;
  target->modelAssetId = model;
  targetRig->entries = sourceRig->entries;
  targetRig->pose.resize(targetModel->nodes.size());
  targetRig->fadeFrom.resize(targetModel->nodes.size());
  // By name: the fighters have the same bones, but each file has meshes of its own among them. And
  // onto the bones at once, since `AnimationSystem` has already posed this frame's figures: left to
  // the next, the new one would be drawn once in the pose it was modelled in, its arms at its sides.
  for (size_t node = 0; node < targetModel->nodes.size() && node < targetRig->nodes.size(); ++node) {
    const auto found = std::ranges::find(sourceModel->nodes, targetModel->nodes[node].name, &ModelNode::name);
    const auto index = static_cast<size_t>(found - sourceModel->nodes.begin());
    if (index < sourceRig->fadeFrom.size())
      targetRig->fadeFrom[node] = sourceRig->fadeFrom[index];
    if (index >= sourceRig->pose.size())
      continue;
    const auto &bone = targetRig->pose[node] = sourceRig->pose[index];
    auto *transform = bone.set ? app.GetEntityComponent<Transform>(targetRig->nodes[node]) : nullptr;
    if (!transform)
      continue;
    transform->position = bone.position;
    transform->rotation = bone.rotation;
    transform->scale = bone.scale;
    app.MarkTransformDirty(targetRig->nodes[node]);
  }
}
auto DuelSystem::StartFight() -> void {
  SaveMatch();
  PlaceFigures();
  // The rules take their clip lengths and the root's travel from the model, so they cannot be made
  // before there is one. Every fighter shares one rig and one set of clips, so whichever the first
  // player is gives the same rules -- which is what lets two machines that drew differently play
  // each other.
  const auto *animator = GetAnimator(0);
  if (const auto *model = animator ? app.GetAsset<ModelAsset>(animator->modelAssetId) : nullptr; model) {
    sim = std::make_shared<DuelSim>(*model, app.TickRate(), RootSpace(*model, ROOT_NODE));
    sim->SetReaction(REACTIONS[opponent]);
  } else {
    spdlog::warn("[Duel] The fighter has no model, so the rules will not run");
    sim.reset();
  }
  // Handed to the network system, which plays them from here on: alone, with the other figure
  // played by `Think`, or against another machine, as the command line says. An application without
  // the system has none to hand them to, and Tick plays them itself.
  // Played again, both seats are the record's, and the player's keys move nobody.
  if (auto *network = app.GetNetwork(); network && sim) {
    if (playback)
      for (auto player = 0; player < DuelSim::PLAYERS; ++player)
        network->SetSeat(player, [this, player](const int64_t tick) { return tick < playback->length ? playback->At(tick)[static_cast<size_t>(player)] : ButtonMask{}; });
    else
      network->SetSeat(1, [rules = sim](const int64_t) { return rules->Think(1); });
    std::shared_ptr<RollbackGame> rules = sim;
    if (!savePath.empty()) {
      const auto *duel = dynamic_cast<Duel *>(&app);
      record = std::make_shared<MatchRecord>();
      record->fighters = picks;
      record->stage = duel ? static_cast<size_t>(duel->GetSystem<StageSystem>()->GetStage()) : 0;
      // Room for a change every tick of a long match, so that noting one is never what allocates.
      record->changes.reserve(RECORD_ROOM);
      rules = std::make_shared<RecordedRules>(sim, record);
    }
    network->Begin(std::move(rules));
  }
  playbackOver = false;
  for (auto index = 0; index < DuelSim::PLAYERS; ++index) {
    shownState[index] = sim ? sim->GetAnimator(index).state : 0;
    shownHealth[index] = 1.f;
    trailHealth[index] = 1.f;
  }
  hitAge = -1.f;
  frames = 0;
  cameraPlaced = false;
}
auto DuelSystem::ForEachFigure(auto &&func) -> void {
  DuelWorld::ForEach<Seat, Animator, Transform>(app, [&](const EntityID id, Seat *seat, Animator *animator, Transform *transform) {
    if (seat->player >= 0 && seat->player < DuelSim::PLAYERS)
      func(seat->player, id, *animator, *transform);
  });
}
auto DuelSystem::GetAnimator(const int player) -> Animator * {
  Animator *found = nullptr;
  ForEachFigure([&](const int seat, const EntityID, Animator &animator, Transform &) {
    if (seat == player)
      found = &animator;
  });
  return found;
}
auto DuelSystem::FindBone(const int player, const std::string &name) -> EntityID {
  auto bone = EntityID::Invalid;
  ForEachFigure([&](const int seat, const EntityID id, Animator &animator, Transform &) {
    const auto *rig = seat == player ? app.GetRig(id) : nullptr;
    const auto *model = rig ? app.GetAsset<ModelAsset>(animator.modelAssetId) : nullptr;
    if (!model)
      return;
    for (size_t node = 0; node < model->nodes.size() && node < rig->nodes.size(); ++node)
      if (model->nodes[node].name == name)
        bone = rig->nodes[node];
  });
  return bone;
}
auto DuelSystem::ChangeFighter(const int step, const int player) -> void {
  const auto count = static_cast<int>(ROSTER.size());
  auto &pick = wanted[static_cast<size_t>(player)];
  pick = static_cast<size_t>(((static_cast<int>(pick) + step) % count + count) % count);
}
auto DuelSystem::ApplyWanted() -> void {
  if (wanted == picks && !matchPending)
    return;
  for (const auto pick : wanted) {
    if (ready[pick])
      continue;
    // Still being read or uploaded, which is the first moments of a run: the match goes on as it is,
    // and the change is made as soon as it can be, rather than with a frame of nobody there.
    if (app.GetAssetState(MakeAssetID(ModelName(ROSTER[pick]))) != AssetState::Failed)
      return;
    spdlog::warn("[Duel] {} did not load, so nobody can fight as them", ROSTER[pick].name);
    wanted = picks;
    matchPending = false;
    return;
  }
  picks = wanted;
  if (matchPending || !sim) {
    matchPending = false;
    StartFight();
  } else {
    // The figure is swapped where it stands, with nothing between, and the fight goes on: every
    // fighter is the same rig with the same clips, so the rules, which were made from the first
    // one's model, play the same whoever is drawn. Both figures are made again, not the one alone, so
    // the other is in its own colours or the second ones as the two now differ or match.
    PlaceFigures();
  }
  spdlog::info("[Duel] Fighting as {}", ROSTER[picks[LocalPlayer()]].name);
}
auto DuelSystem::Tick() -> void {
  if (!sim)
    return;
  // With a network system the rules have already been played by the time this runs, however many
  // times that took -- a tick, none while waiting for the other player, or several to put right a
  // guess -- and the scene only has to be made to agree with wherever they have got to. Without
  // one, this plays the tick itself: the player is the first figure and the second is the second
  // player's while one plays here and `Think`'s otherwise.
  if (!app.GetNetwork()) {
    const std::array<ButtonMask, DuelSim::PLAYERS> buttons{app.GetButtons(), app.GetLocalPlayers() > 1 ? app.GetButtons(1) : sim->Think(1)};
    sim->Advance(sim->GetTick(), buttons, false);
  }
  SyncAnimators();
}
auto DuelSystem::SyncAnimators() -> void {
  ForEachFigure([&](const int player, const EntityID, Animator &scene, Transform &) {
    const auto &rules = sim->GetAnimator(player);
    // Entering is what starts the fade out of the pose that was showing, so it is done when the
    // state changes, and when the same one begins again -- which is the clock going back.
    if (scene.state != rules.state || rules.stateTicks < scene.stateTicks)
      if (const auto *controller = app.GetAsset<AnimatorController>(scene.controller); controller)
        Enter(scene, *controller, rules.state);
    scene.stateTicks = rules.stateTicks;
    scene.finished = rules.finished;
    scene.phase = rules.phase;
    scene.previousPhase = rules.previousPhase;
  });
}
auto DuelSystem::CheckRootSpace() -> void {
  ForEachFigure([&](const int player, const EntityID id, Animator &animator, Transform &) {
    const auto *rig = player == 0 ? app.GetRig(id) : nullptr;
    const auto *model = rig ? app.GetAsset<ModelAsset>(animator.modelAssetId) : nullptr;
    if (!model)
      return;
    for (size_t node = 0; node < model->nodes.size() && node < rig->nodes.size(); ++node) {
      if (model->nodes[node].name != ROOT_NODE)
        continue;
      const auto *parent = app.GetEntityComponent<WorldMatrix>(app.GetEntityParent(rig->nodes[node]));
      const auto *self = app.GetEntityComponent<WorldMatrix>(id);
      if (!parent || !self)
        return;
      // As `AnimationSystem::Tick` has it: the root's parent in the world, taken back out through the
      // figure's own facing.
      const glm::mat3 facing{glm::normalize(glm::vec3(self->matrix[0])), glm::normalize(glm::vec3(self->matrix[1])), glm::normalize(glm::vec3(self->matrix[2]))};
      const auto live = glm::transpose(facing) * glm::mat3(parent->matrix);
      const auto &mine = sim->GetRootSpace();
      auto difference = .0f;
      for (auto column = 0; column < 3; ++column)
        for (auto row = 0; row < 3; ++row)
          difference = std::max(difference, std::abs(live[column][row] - mine[column][row]));
      spdlog::debug("[Duel] Root space differs from the scene's by at most {:.5f}", difference);
      if (difference > 1e-3f)
        spdlog::warn("[Duel] The rules and the animation system disagree about how far the root travels, so the figures will not walk at the speed the clips were made for");
      return;
    }
  });
}
auto DuelSystem::Update(const float) -> void {
  // The second player's own pick while they play here; over a network the other fighter is the
  // other machine's.
  const auto *network = app.GetNetwork();
  const auto *netplay = network ? network->GetNetplay() : nullptr;
  const auto players = netplay && netplay->IsOnline() ? 1 : static_cast<int>(app.GetLocalPlayers());
  for (auto player = 0; player < players; ++player) {
    if (app.IsBindingPressed(PREVIOUS_FIGHTER_BINDING, static_cast<size_t>(player)))
      ChangeFighter(-1, player == 0 ? LocalPlayer() : player);
    if (app.IsBindingPressed(NEXT_FIGHTER_BINDING, static_cast<size_t>(player)))
      ChangeFighter(1, player == 0 ? LocalPlayer() : player);
  }
  TakeInFighters();
  ApplyWanted();
  clock += app.DeltaTime();
  if (!sim)
    return;
  if (playback && !playbackOver && sim->GetTick() >= playback->length) {
    playbackOver = true;
    spdlog::info("[Duel] The match played again has ended, at tick {}, and both now stand still", playback->length);
  }
  if (++frames == 10)
    CheckRootSpace();
  const auto alpha = app.TickAlpha();
  ForEachFigure([&](const int player, const EntityID id, Animator &animator, Transform &transform) {
    const auto &fighter = sim->GetFighter(player);
    // The model looks along +Z. A quarter turn one way or the other lays that along the floor.
    transform.position = {glm::mix(fighter.previous, fighter.position, alpha), .0f, .0f};
    transform.rotation = glm::angleAxis(glm::radians(90.f * fighter.facing), glm::vec3(.0f, 1.f, .0f));
    app.MarkTransformDirty(id);
    // A blow knocks the head back, and a figure that kept looking straight on through it would not
    // seem to have felt it. So the watching lets go while one lands and comes back after.
    if (auto *watch = FindGoal(animator, "watch"); watch) {
      const auto wanted = animator.state == Hit ? .0f : 1.f;
      watch->weight += (wanted - watch->weight) * std::min(1.f, WATCH_EASE * app.DeltaTime());
    }
  });
  // The sparks are drawn from what the rules have recorded and not set off by them. A blow that a
  // later correction throws again, or throws somewhere else, is found by its tick and not shown a
  // second time; one that turns out never to have landed has already been seen, and that is the
  // price of showing it when it first seemed to.
  for (auto &impact : sim->GetImpacts()) {
    if (impact.shown)
      continue;
    impact.shown = true;
    // A blow stopped by a guard is the ring alone: the sparks, the flash and the shake say a blow
    // landed, and a block that showed them too would read as one.
    if (impact.blocked)
      if (auto *ring = shockwave ? DuelWorld::Get<ParticleEmitter>(app, shockwave) : nullptr; ring) {
        DuelWorld::Game(app).Entity<ParticleObject>(shockwave).At({impact.x, impact.height, .0f});
        ++ring->fired;
      }
    if (!impact.hit)
      continue;
    if (auto *emitter = sparks ? DuelWorld::Get<ParticleEmitter>(app, sparks) : nullptr; emitter) {
      DuelWorld::Game(app).Entity<ParticleObject>(sparks).At({impact.x, impact.height, .0f});
      ++emitter->fired;
    }
    if (auto *ring = shockwave ? DuelWorld::Get<ParticleEmitter>(app, shockwave) : nullptr; ring) {
      DuelWorld::Game(app).Entity<ParticleObject>(shockwave).At({impact.x, impact.height, .0f});
      ++ring->fired;
    }
    hitAge = .0f;
    hitStrength = sim->GetAnimator(impact.attacker).state == Kicking ? 1.f : .7f;
    hitPoint = {impact.x, impact.height, .0f};
  }
  // Dust where a figure lunges or jumps off or is knocked back, struck or on guard: the moment its
  // state becomes one of those.
  for (auto index = 0; index < DuelSim::PLAYERS; ++index) {
    const auto state = sim->GetAnimator(index).state;
    if (state != shownState[index] && (state == Lunge || state == Jumping || state == Hit || state == Blocking))
      if (auto *puff = dust ? DuelWorld::Get<ParticleEmitter>(app, dust) : nullptr; puff) {
        DuelWorld::Game(app).Entity<ParticleObject>(dust).At({sim->GetFighter(index).position, .05f, .0f});
        ++puff->fired;
      }
    shownState[index] = state;
  }
  ShowImpact(app.DeltaTime());
  MoveCamera(app.DeltaTime());
  DrawHud();
}
auto DuelSystem::ShowImpact(const float deltaTime) -> void {
  auto *effects = app.GetSceneSingleton<ScreenEffects>();
  if (!effects)
    return;
  // Written whole every frame, so whatever the last blow left is gone once it is over. The stage's
  // system runs after this one and lays its lightning over the top.
  *effects = ScreenEffects{};
  if (hitAge < .0f)
    return;
  const auto t = hitAge;
  const auto s = hitStrength;
  const auto Fade = [t](const float length) {
    return std::clamp(1.f - t / length, .0f, 1.f);
  };
  // The frame a cel animator cuts in as the blow lands: two tones, inverted. A kick holds it for
  // four frames, a punch for two.
  //
  // Both of those and the flash after them are whole-screen changes of brightness several times a
  // minute, which is the thing `--no-flash` is for: without them a blow still has its lines, its
  // smear and its shake.
  const auto impactLength = flashing ? (s > .9f ? .066f : .033f) : .0f;
  effects->impact = t < impactLength ? 1.f : .0f;
  effects->flash = flashing && t >= impactLength ? .4f * s * Fade(.16f) : .0f;
  effects->flashColor = {1.f, .96f, .88f};
  effects->speedLines = s * Fade(.45f);
  effects->radialBlur = .55f * s * Fade(.22f);
  effects->aberration = 9.f * s * Fade(.3f);
  // Centred where the blow landed, as the picture sees it.
  if (const auto *camera = app.GetCamera()) {
    const auto clip = camera->transform.projection * camera->transform.view * glm::vec4(hitPoint, 1.f);
    if (clip.w > .0f)
      effects->focus = {clip.x / clip.w * .5f + .5f, .5f - clip.y / clip.w * .5f};
  }
  hitAge += deltaTime;
  if (hitAge > HIT_LENGTH)
    hitAge = -1.f;
}
auto DuelSystem::MoveCamera(const float deltaTime) -> void {
  const auto alpha = app.TickAlpha();
  const auto &first = sim->GetFighter(0);
  const auto &second = sim->GetFighter(1);
  const auto a = glm::mix(first.previous, first.position, alpha);
  const auto b = glm::mix(second.previous, second.position, alpha);
  const auto distance = std::clamp(CAMERA_BASE + std::abs(a - b) * CAMERA_SPREAD, CAMERA_NEAREST, CAMERA_FURTHEST);
  AimCamera({(a + b) * .5f, 1.05f, .0f}, distance, deltaTime);
}
auto DuelSystem::AimCamera(const glm::vec3 &focus, const float distance, const float deltaTime) -> void {
  const auto cameraEntity = app.GetCameraEntity();
  auto *place = DuelWorld::Get<Transform>(app, cameraEntity);
  if (!place)
    return;
  // Placed where it belongs on the first frame rather than eased there from wherever the scene was
  // built with it, which would open every match with a swoop.
  const auto ease = cameraPlaced ? 1.f - std::exp(-CAMERA_EASE * deltaTime) : 1.f;
  cameraPlaced = true;
  cameraFocus += (focus - cameraFocus) * ease;
  cameraDistance += (distance - cameraDistance) * ease;
  // A blow shakes the camera, hard for an instant and settling, along two waves that never line up.
  const auto shake = hitAge >= .0f ? HIT_SHAKE * hitStrength * std::clamp(1.f - hitAge / .3f, .0f, 1.f) : .0f;
  const glm::vec3 jolt{std::sin(clock * 71.f) * shake, std::sin(clock * 53.f + 1.3f) * shake, .0f};
  // Higher as it pulls back, so the floor between two figures far apart still shows.
  place->position = glm::vec3(cameraFocus.x, 1.3f + (cameraDistance - CAMERA_NEAREST) * .1f, cameraDistance) + jolt;
  place->rotation = LookRotation(cameraFocus + jolt * .5f - place->position);
  app.MarkTransformDirty(cameraEntity);
}
auto DuelSystem::DrawHud() -> void {
  const auto [surfaceWidth, surfaceHeight] = app.GetSurfaceSize();
  if (surfaceWidth <= 0 || surfaceHeight <= 0)
    return;
  const auto width = static_cast<float>(surfaceWidth);
  // Sized against a picture a thousand and eighty high, so the bars keep their place on any window.
  const auto unit = static_cast<float>(surfaceHeight) / 1080.f;
  auto &overlay = app.GetOverlay();
  // The two meet in the middle, with one gap all round: between their frames as at each side of the
  // window and above.
  const auto gap = 33.f * unit;
  const auto border = 3.f * unit;
  const auto barWidth = (width - 3.f * gap - 4.f * border) * .5f;
  const auto barHeight = 22.f * unit;
  const auto top = gap + border;
  const auto margin = top;
  const auto deltaTime = app.DeltaTime();
  for (auto index = 0; index < DuelSim::PLAYERS; ++index) {
    // A player's bar is what the other has landed on them, a bar's worth at a time.
    const auto taken = sim->GetFighter(1 - index).hits;
    const auto wanted = taken > 0 && taken % BAR_HITS == 0 ? .0f : 1.f - static_cast<float>(taken % BAR_HITS) / BAR_HITS;
    shownHealth[index] += (wanted - shownHealth[index]) * std::min(1.f, 18.f * deltaTime);
    // The trail waits and then catches up slowly, which is what lets a blow's damage be read.
    trailHealth[index] = wanted > trailHealth[index] ? wanted : trailHealth[index] + (shownHealth[index] - trailHealth[index]) * std::min(1.f, 1.8f * deltaTime);
    const auto right = index == 1;
    // The bar's inner end, the one towards the middle.
    const auto edge = right ? width - margin - barWidth : margin + barWidth;
    // An anchor is a corner of the window and the offset is measured from it, so what is held by its
    // right edge is placed by how far that edge is from the window's.
    const auto frameLeft = (right ? edge : edge - barWidth) - border;
    overlay.DrawRect({frameLeft, gap}, {barWidth + 2.f * border, barHeight + 2.f * border}, {.02f, .02f, .04f, .85f}, TextAnchor::TopLeft);
    const auto Fill = [&](const float share, const glm::vec4 &colour) {
      const auto length = barWidth * std::clamp(share, .0f, 1.f);
      const auto start = right ? edge + barWidth - length : edge - barWidth;
      overlay.DrawRect({start, top}, {length, barHeight}, colour, TextAnchor::TopLeft);
    };
    // What is left is held against the outer edge, so a blow takes its bite out of the end nearest
    // the middle, where both players are looking.
    Fill(trailHealth[index], {1.f, .92f, .8f, .9f});
    const auto health = shownHealth[index];
    Fill(health, health > .3f ? DisplayColor({1.f, .62f, .08f}) : DisplayColor({1.f, .12f, .05f}));
  }
}
} // namespace duel
