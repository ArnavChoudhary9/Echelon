#include <doctest.h>

#include "Echelon/Renderer/RendererService.hpp"
#include "Echelon/Scene/Scene.hpp"

using namespace Echelon;

namespace {

    // Only what every renderer must implement.
    class MinimalRenderer : public RendererAPI {
    public:
        bool         Init(const Ref<Device>&) override { return true; }
        void         Shutdown() override {}
        void         Render(const Ref<Scene>&, const RenderView&, const Ref<Texture>&) override {}
        RendererInfo GetInfo() const override { return {}; }
    };

} // namespace

TEST_CASE("RendererAPI: picking is unsupported by default, which is not the same as background") {
    MinimalRenderer renderer;
    CHECK(renderer.Pick(0, 0) == std::nullopt);
    CHECK(renderer.GetStats().DrawCalls == 0);
}

TEST_CASE("Renderer: without a device or a renderer, rendering does nothing") {
    auto& renderer = Renderer::Get();
    CHECK(renderer.GetOutput() == nullptr);
    renderer.OnResize(0, 0);
    renderer.OnResize(64, 64);
    CHECK(renderer.GetOutput() == nullptr);
    renderer.Render(CreateRef<Scene>("Test"), {});
    renderer.Render(nullptr, {});
}
