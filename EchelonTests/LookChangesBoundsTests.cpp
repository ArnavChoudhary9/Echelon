#include <doctest.h>

#include "Echelon/Asset/Mesh/Mesh.hpp"
#include "RendererBase/RenderGraph.hpp"

#include "glm/gtc/matrix_transform.hpp"

using namespace Echelon;

static std::vector<MeshVertex> Corners(const glm::vec3& a, const glm::vec3& b) {
    std::vector<MeshVertex> v(2);
    v[0].Position = a;
    v[1].Position = b;
    return v;
}

TEST_CASE("Mesh: bounds come from the vertices and follow a reload") {
    Mesh mesh;
    mesh.SetData(Corners({ 10, -2, 3 }, { 30, 4, 1 }), { 0, 1 });
    CHECK(mesh.GetBoundsMin() == glm::vec3(10, -2, 1));
    CHECK(mesh.GetBoundsMax() == glm::vec3(30, 4, 3));

    auto fresh = CreateRef<Mesh>();
    fresh->SetData(Corners({ -1, -1, -1 }, { 1, 1, 1 }), { 0, 1 });
    mesh.ReloadFrom(fresh);
    CHECK(mesh.GetBoundsMin() == glm::vec3(-1));
    CHECK(mesh.GetBoundsMax() == glm::vec3(1));

    mesh.SetData({}, {});
    CHECK(mesh.GetBoundsMin() == glm::vec3(0));
    CHECK(mesh.GetBoundsMax() == glm::vec3(0));
}

TEST_CASE("Shadow bounds: an off-centre box is moved, rotated and scaled with its object") {
    glm::mat4 t = glm::translate(glm::mat4(1.0f), { 100, 0, 0 });
    t = glm::rotate(t, glm::radians(90.0f), { 0, 1, 0 });   // +x now points along -z
    t = glm::scale(t, { 2, 3, 1 });

    glm::vec3 min(1e9f), max(-1e9f);
    ExtendBounds(min, max, t, { 10, 0, -1 }, { 20, 1, 1 });
    CHECK(glm::length(min - glm::vec3(99, 0, -40)) < 1e-3f);
    CHECK(glm::length(max - glm::vec3(101, 3, -20)) < 1e-3f);
}
