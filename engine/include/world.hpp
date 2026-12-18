#pragma once
#include <application.hpp>
#include <archetype.hpp>
#include <component_traits.hpp>
#include <engine_archetypes.hpp>
#include <entity_manager.hpp>
#include <game_builder.hpp>
#include <gpu_archetype.hpp>
#include <span>
#include <string>
#include <type_list.hpp>
#include <type_traits>
#include <utility>
#include <vector>
namespace kuki {
namespace detail {
  template <typename List>
  inline constexpr bool DistinctSignatures = true;
  template <typename A, typename... As>
  inline constexpr bool DistinctSignatures<TypeList<A, As...>> = ((A::bits != As::bits) && ...) && DistinctSignatures<TypeList<As...>>;
  template <typename List>
  struct ComponentsOfImpl;
  template <typename... As>
  struct ComponentsOfImpl<TypeList<As...>> {
    using Type = Unique<Concat<typename As::List...>>;
  };
  template <typename A>
  using OnCpu = std::conditional_t<IsGpuArchetype<A>, TypeList<>, TypeList<A>>;
  template <typename A>
  using OnGpu = std::conditional_t<IsGpuArchetype<A>, TypeList<A>, TypeList<>>;
} // namespace detail
/// @brief Every archetype a game makes entities of: the engine's own, and the ones listed.
///
/// A game names one, gives it to its `SystemApplication`, and from then on the compiler knows what
/// the game's entities can be made of. The checks it makes are the point:
///
/// - no two archetypes of the world have the same components, so a signature always names one;
/// - no two components share an id, which is what two `KUKI_COMPONENT` lines given the same index
///   would otherwise do quietly, each overwriting the other's column;
/// - `Create<A>` and the builder from `Game` refuse an archetype the world does not list, which at
///   run time would have made no entity;
/// - `ForEach<Q...>` refuses a query no archetype of the world matches, which at run time would
///   have visited nothing, and visits only the archetypes the compiler found to match.
///
/// A `GpuArchetype` is listed among the others, and has nothing to do with them from there on: its
/// entities are made with `Create<A>(app, row)`, and no query visits them.
///
/// The application's one scene is given the world's archetypes when it is made
/// (`Application::SetArchetypes`), and none after: it holds the archetypes its world lists and no
/// others.
template <IsWorldArchetype... As>
struct World {
  using Archetypes = Concat<EngineArchetypes, detail::OnCpu<As>...>;
  /// @brief Those whose entities live on the GPU alone.
  using GpuArchetypes = Concat<detail::OnGpu<As>...>;
  using Components = typename detail::ComponentsOfImpl<Archetypes>::Type;
  static_assert(IsUnique<Archetypes>, "World: an archetype is listed twice, or is one of the engine's (EngineArchetypes), which every world has already");
  static_assert(IsUnique<GpuArchetypes>, "World: a GPU archetype is listed twice");
  static_assert(detail::DistinctSignatures<Archetypes>, "World: two archetypes have the same components; an entity's components have to name one archetype");
  static_assert(HasDistinctIds<Components>, "World: two components have the same id -- two KUKI_COMPONENT lines were given the same index");
  /// @brief Whether an archetype with these components is one of the world's.
  template <typename A>
  static constexpr bool Has = AnyType(Archetypes{}, []<typename B>() { return B::bits == A::bits; });
  /// @brief Whether any archetype of the world is one a query visits.
  template <typename... Q>
  static constexpr bool Matches = AnyType(Archetypes{}, []<typename B>() { return QueryMatches<Q...>(B::bits); });
  /// @brief Whether any archetype of the world has the component.
  template <typename C>
  static constexpr bool Uses = Contains<Components, C>;
  /// @brief The archetypes to give the scene, for `SystemApplication`.
  static auto Specs() -> std::vector<ArchetypeSpec> {
    return MakeArchetypeSpecs(Archetypes{});
  }
  /// @brief Makes an entity of one of the world's archetypes.
  template <IsArchetype A>
  static auto Create(Application &app) -> EntityID {
    static_assert(Has<A>, "World::Create: this world does not declare that archetype, so no scene of it can hold one");
    return app.CreateEntity(A::Mask());
  }
  /// @brief Makes an entity of one of the world's drawn archetypes in the pool of a mesh and a
  /// material. See `Application::CreateEntity`.
  template <IsArchetype A>
  static auto Create(Application &app, const PoolKey &pool) -> EntityID {
    static_assert(Has<A>, "World::Create: this world does not declare that archetype, so no scene of it can hold one");
    static_assert(A::template Has<Pooled>, "World::Create: only an archetype that is drawn -- one with `Renderable` in it -- has pools");
    return app.CreateEntity(A::Mask(), pool);
  }
  /// @brief Sends one entity to the GPU, where it lives from then on. Waits for nothing, and there is
  /// no id to hand back.
  /// @return Whether there was room: the system that moves them says how many there may be
  /// (`CrowdSystem::Configure`), and until it has, there is none.
  template <IsGpuArchetype A>
  static auto Create(Application &app, const typename A::RowType &row) -> bool {
    static_assert(Contains<GpuArchetypes, A>, "World::Create: this world does not declare that GPU archetype");
    return app.CreateGpuEntity(GpuRowTraits<typename A::RowType>::KERNEL, std::as_bytes(std::span(&row, 1)));
  }
  /// @brief Makes a pool of one of the world's drawn archetypes ahead of its entities.
  template <IsArchetype A>
  static auto CreatePool(Application &app, const PoolKey &pool, PoolSettings settings = {}) -> bool {
    static_assert(Has<A>, "World::CreatePool: this world does not declare that archetype");
    static_assert(A::template Has<Pooled>, "World::CreatePool: only an archetype that is drawn -- one with `Renderable` in it -- has pools");
    return app.CreatePool(A::Mask(), pool, std::move(settings));
  }
  /// @brief Places a model with a root of one of the world's archetypes. See `AssetManager::Instantiate`.
  template <IsArchetype Root = ModelRoot>
  static auto Instantiate(Application &app, const std::string &asset) -> EntityID {
    static_assert(Has<Root>, "World::Instantiate: this world does not declare that archetype for a model's root");
    return app.InstantiateAsset(asset, Root::Mask());
  }
  /// @brief Calls `func(id, components...)` for every entity the query matches.
  ///
  /// As `EntityManager::ForEach`, but the archetypes it visits are chosen by the compiler: the loop
  /// runs once for each archetype of the world that matches, and the rest are never looked at. A
  /// query that matches none of them is not one that would have found nothing; it is a mistake, and
  /// does not compile.
  template <typename... Q>
  static auto ForEach(Application &app, auto &&func) -> void {
    static_assert((!IsGpuRow<typename QueryTraits<Q>::Type> && ...), "World::ForEach: that entity lives on the GPU alone and is never read back -- its kernel works on it, and what the rules need is an entity of an Archetype");
    static_assert(IsQuery<Q...>, "World::ForEach: every parameter must be a component, Optional<component> or Without<component>; at least one must be required; and none may be both required and excluded");
    static_assert(Matches<Q...>, "World::ForEach: no archetype of this world has every component this query requires and none it excludes, so it could never visit anything");
    auto *entities = app.Entities();
    if (!entities)
      return;
    ForEachType(Archetypes{}, [&]<typename A>() {
      if constexpr (QueryMatches<Q...>(A::bits))
        entities->template ForEachOf<A, Q...>(func);
    });
  }
  /// @brief One component of an entity, or null if the entity has none.
  template <typename C>
  static auto Get(Application &app, const EntityID id) -> C * {
    static_assert(!IsGpuRow<C>, "World::Get: that entity lives on the GPU alone and is never read back -- what the rules need is an entity of an Archetype");
    static_assert(IsGpuRow<C> || IsComponent<C>, "World::Get: not a component -- the engine's are listed in component_traits.hpp, a game's made one by KUKI_COMPONENT");
    static_assert(!IsComponent<C> || Uses<C>, "World::Get: no archetype of this world has that component");
    if constexpr (IsComponent<C>)
      return app.GetEntityComponent<C>(id);
    else
      return nullptr;
  }
  /// @brief The builder, with every entity it makes checked against this world.
  static auto Game(Application &app, const std::string &name = "") -> GameBuilder<World> {
    return GameBuilder<World>(app, name);
  }
};
template <typename T>
inline constexpr bool IsWorldType = false;
template <typename... As>
inline constexpr bool IsWorldType<World<As...>> = true;
template <typename T>
concept IsWorld = IsWorldType<T>;
/// @brief The world of an application that adds no archetypes of its own.
using EngineWorld = World<>;
} // namespace kuki
