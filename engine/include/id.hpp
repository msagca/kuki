#pragma once
#include <cstdint>
#include <functional>
#include <kuki_engine_export.h>
#include <string>
#include <string_view>
namespace kuki {
template <typename T>
struct ID {
public:
  ID() = default;
  explicit ID(long long);
  static const ID First;
  static const ID Invalid;
  auto ToString() const -> std::string;
  auto operator++() -> ID &;
  auto operator++(int) -> ID;
  auto operator+=(long long) -> ID &;
  auto operator<(const ID &) const noexcept -> bool = default;
  auto operator==(const ID &) const noexcept -> bool = default;
  explicit operator bool() const;
  explicit operator int() const;
  operator long long() const;
private:
  long long value{Invalid};
};
template <typename T>
ID<T>::ID(long long value)
  : value(value) {}
template <typename T>
const ID<T> ID<T>::First{0};
template <typename T>
const ID<T> ID<T>::Invalid{-1};
template <typename T>
std::string ID<T>::ToString() const {
  return std::to_string(value);
}
template <typename T>
auto ID<T>::operator++() -> ID<T> & {
  ++value;
  return *this;
}
template <typename T>
auto ID<T>::operator++(int) -> ID<T> {
  ID<T> temp = *this;
  ++*this;
  return temp;
}
template <typename T>
auto ID<T>::operator+=(long long increment) -> ID<T> & {
  value += increment;
  return *this;
}
template <typename T>
ID<T>::operator bool() const {
  return *this != Invalid;
}
template <typename T>
ID<T>::operator int() const {
  return static_cast<int>(value);
}
template <typename T>
ID<T>::operator long long() const {
  return value;
}
/// @brief An asset's one identity: the hash of its name.
///
/// A file's name is its path relative to the executable as it was loaded (`model/pawn.glb`), and an
/// asset made in code is named by whoever made it (`MakeAssetID("Cube")`). Nothing else names an
/// asset: there is no map from names to ids, since finding an asset by name is hashing the name, and
/// an id is the same on every run and every machine, which a shared map or a replay can rely on.
///
/// Two names that hash alike are one id, and the asset manager refuses the second (`AssetManager::Add`).
/// At 64 bits that wants billions of assets before it is likely.
struct AssetID {
  uint64_t value{};
  constexpr AssetID() = default;
  constexpr explicit AssetID(const uint64_t value)
    : value(value) {}
  static const AssetID Invalid;
  constexpr auto operator==(const AssetID &) const -> bool = default;
  constexpr explicit operator bool() const { return value != 0; }
};
inline constexpr AssetID AssetID::Invalid{};
/// @brief The id of the asset named `name`: FNV-1a over its bytes, never the invalid nought.
constexpr auto MakeAssetID(const std::string_view name) -> AssetID {
  constexpr uint64_t BASIS = 14695981039346656037ULL;
  constexpr uint64_t PRIME = 1099511628211ULL;
  auto hash = BASIS;
  for (const auto c : name) {
    hash ^= static_cast<uint8_t>(c);
    hash *= PRIME;
  }
  return AssetID(hash ? hash : 1);
}
using EntityID = ID<class Entity>;
using GenCount = ID<class Generation>;
using PassID = ID<class Pass>;
} // namespace kuki
namespace std {
template <>
struct hash<kuki::AssetID> {
  auto operator()(const kuki::AssetID &id) const noexcept -> size_t {
    return hash<uint64_t>{}(id.value);
  }
};
template <>
struct hash<kuki::EntityID> {
  auto operator()(const kuki::EntityID &id) const noexcept -> size_t {
    return hash<long long>{}(id);
  }
};
template <>
struct hash<kuki::PassID> {
  auto operator()(const kuki::PassID &id) const noexcept -> size_t {
    return hash<long long>{}(id);
  }
};
} // namespace std
