// expect: a graph cannot do without this pass
// A game leaving the scene pass out of its graph, which would draw nothing.
#include <render_pass.hpp>
constexpr auto passes = kuki::DEFAULT_PASSES.Without<kuki::RenderPass::Scene>();
static_assert(!passes.Has(kuki::RenderPass::Scene));
