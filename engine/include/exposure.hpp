#pragma once
namespace kuki {
/// @brief Stops of exposure compensation a camera starts with (`Camera::exposure`).
///
/// Zero means the scene reaches the curve at the radiance the lights emit, which is the only
/// defensible default: any other is a guess about how bright someone's scene is, silently folded
/// into every image until they find the control and take it back out.
inline constexpr float DEFAULT_EXPOSURE = .0f;
} // namespace kuki
