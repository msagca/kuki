#pragma once
#include <concepts>
#include <functional>
namespace kuki {
template <typename T>
concept IsHashable = requires(const T &t) {
  { std::hash<T>{}(t) } -> std::convertible_to<size_t>;
};
class System;
template <typename T>
concept IsSystem = std::is_base_of_v<System, T>;
struct Asset;
template <typename T>
concept IsAsset = std::is_base_of_v<Asset, T>;
template <typename... T>
concept AreUnsignedInt = (std::convertible_to<T, unsigned int> && ...);
template <typename... T>
concept AreSizeT = (std::convertible_to<T, size_t> && ...);
template <typename S, typename T>
using ConstCorrectPointer = std::conditional_t<std::is_const_v<std::remove_reference_t<S>>, const T *, T *>;
template <typename S, typename T>
using ConstCorrectValue = std::conditional_t<std::is_const_v<std::remove_reference_t<S>>, const T, T>;
template <typename S, typename CT, typename T>
using ConstBasedValue = std::conditional_t<std::is_const_v<std::remove_reference_t<S>>, CT, T>;
} // namespace kuki
