// expect: the bloom is two passes
// A game leaving out the bright pass but keeping the blur, which would then blur nothing.
#include <render_pass.hpp>
constexpr auto passes = kuki::DEFAULT_PASSES.Without<kuki::RenderPass::BrightPassFilter>();
static_assert(!passes.Has(kuki::RenderPass::BrightPassFilter));
