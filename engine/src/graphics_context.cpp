#include <graphics_context.hpp>
#include <memory>
#include <spdlog/spdlog.h>
#ifdef KUKI_HAS_DIRECTX
#include <dx_context.hpp>
#endif
namespace kuki {
auto GraphicsContext::Create() -> std::unique_ptr<GraphicsContext> {
  // No fallback: there is one backend, and a context that cannot draw what the engine draws is no
  // answer. A null context makes `Application` stop with this reason.
#ifdef KUKI_HAS_DIRECTX
  return std::make_unique<DXContext>();
#else
  spdlog::error("[GraphicsContext] Direct3D 12 is not available in this build, and there is no other backend");
  return nullptr;
#endif
}
} // namespace kuki
