#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Asset/Importers/OBJ/OBJImporter.hpp"
#include "Echelon/Asset/Mesh/Mesh.hpp"

#include <cmath>

using namespace Echelon;

namespace {

Ref<Mesh> ImportOBJ(const std::string& text) {
    TempDir dir;
    const ImportResult result = OBJImporter().Import(ImportContext(dir.Write("mesh.obj", text)));
    REQUIRE_MESSAGE(result.IsSuccess(), result.GetMessage());
    auto mesh = result.GetAs<Mesh>();
    REQUIRE(mesh);
    // Layout: one vertex per corner, indexed in order, whole triangles only.
    REQUIRE(mesh->GetIndices().size() == mesh->GetVertices().size());
    REQUIRE(mesh->GetIndices().size() % 3 == 0);
    for (uint32_t i = 0; i < mesh->GetIndices().size(); ++i) REQUIRE(mesh->GetIndices()[i] == i);
    return mesh;
}

void CheckVec(const glm::vec3& actual, const glm::vec3& expected) {
    INFO("actual (" << actual.x << ", " << actual.y << ", " << actual.z << "), expected ("
                    << expected.x << ", " << expected.y << ", " << expected.z << ")");
    CHECK(glm::length(actual - expected) < 1e-5f);   // false for NaN
}

void CheckNormal(const Ref<Mesh>& mesh, size_t vertex, const glm::vec3& expected) {
    CAPTURE(vertex);
    CheckVec(mesh->GetVertices().at(vertex).Normal, expected);
}

// A fold along the Z axis: `1 2 3` faces +Y, `1 4 2` faces +X.
const std::string kFold = "v 0 0 0\nv 0 0 1\nv 1 0 0\nv 0 2 0\n";
const glm::vec3 kUp{ 0, 1, 0 }, kRight{ 1, 0, 0 };
// Weighted by corner angle: 90 and 90 degrees at position 1, atan(2) and 45 at position 2.
const glm::vec3 kBlend1 = glm::normalize(glm::vec3(1, 1, 0));
const glm::vec3 kBlend2 = glm::normalize(glm::vec3(std::atan(2.0f), std::atan(1.0f), 0));

} // namespace

TEST_CASE("OBJImporter: missing normals are flat without a smoothing group") {
    for (const char* smoothing : { "", "s 0\n", "s off\n" }) {
        CAPTURE(smoothing);
        auto mesh = ImportOBJ(kFold + smoothing + "f 1 2 3\nf 1 4 2\n");
        REQUIRE(mesh->GetVertexCount() == 6);
        for (size_t i = 0; i < 3; ++i) CheckNormal(mesh, i, kUp);
        for (size_t i = 3; i < 6; ++i) CheckNormal(mesh, i, kRight);
    }
}

TEST_CASE("OBJImporter: a tiny triangle still gets its face normal") {
    auto mesh = ImportOBJ("v 0 0 0\nv 0 0 1e-15\nv 1e-15 0 0\nf 1 2 3\n");
    CheckNormal(mesh, 0, kUp);
}

TEST_CASE("OBJImporter: missing normals are angle-weighted within a smoothing group") {
    // `g` and `o` split the surface into two shapes; the group still spans them.
    for (const char* split : { "", "g other\n", "o other\n" }) {
        CAPTURE(split);
        auto mesh = ImportOBJ(kFold + "s 1\nf 1 2 3\n" + split + "f 1 4 2\n");
        REQUIRE(mesh->GetVertexCount() == 6);
        CheckNormal(mesh, 0, kBlend1);
        CheckNormal(mesh, 1, kBlend2);
        CheckNormal(mesh, 2, kUp);
        CheckNormal(mesh, 3, kBlend1);
        CheckNormal(mesh, 4, kRight);
        CheckNormal(mesh, 5, kBlend2);
    }
}

TEST_CASE("OBJImporter: different smoothing groups do not blend") {
    auto mesh = ImportOBJ(kFold + "s 1\nf 1 2 3\ns 2\nf 1 4 2\n");
    REQUIRE(mesh->GetVertexCount() == 6);
    for (size_t i = 0; i < 3; ++i) CheckNormal(mesh, i, kUp);
    for (size_t i = 3; i < 6; ++i) CheckNormal(mesh, i, kRight);
}

TEST_CASE("OBJImporter: authored normals and texture coordinates are kept") {
    auto mesh = ImportOBJ(kFold + "vn 1 0 0\nvt 0.25 0.75\ns 1\nf 1/1/1 2/1/1 3/1/1\n");
    REQUIRE(mesh->GetVertexCount() == 3);
    for (size_t i = 0; i < 3; ++i) {
        CheckNormal(mesh, i, { 1, 0, 0 });
        CHECK(mesh->GetVertices()[i].TexCoord == glm::vec2(0.25f, 0.75f));
    }
}

TEST_CASE("OBJImporter: only the missing normals are filled in") {
    // Corner 2 has no normal, corner 3 names one that does not exist.
    auto flat = ImportOBJ(kFold + "vn 1 0 0\nf 1//1 2 3//9\n");
    REQUIRE(flat->GetVertexCount() == 3);
    CheckNormal(flat, 0, { 1, 0, 0 });
    CheckNormal(flat, 1, kUp);
    CheckNormal(flat, 2, kUp);

    // A triangle with authored normals still shapes its neighbour's smooth ones.
    auto smooth = ImportOBJ(kFold + "vn 1 0 0\ns 1\nf 1//1 2//1 3//1\nf 1 4 2\n");
    REQUIRE(smooth->GetVertexCount() == 6);
    for (size_t i = 0; i < 3; ++i) CheckNormal(smooth, i, { 1, 0, 0 });
    CheckNormal(smooth, 3, kBlend1);
    CheckNormal(smooth, 4, kRight);
    CheckNormal(smooth, 5, kBlend2);
}

TEST_CASE("OBJImporter: degenerate triangles get finite unit normals") {
    for (const char* smoothing : { "s 0\n", "s 1\n" }) {
        CAPTURE(smoothing);
        // A repeated corner, a zero-area line, then a valid triangle sharing corner 1.
        auto mesh = ImportOBJ(kFold + "v 0 0 2\n" + smoothing + "f 1 1 2\nf 1 2 5\nf 1 2 3\n");
        REQUIRE(mesh->GetVertexCount() == 9);
        for (const auto& v : mesh->GetVertices())
            CHECK(std::abs(glm::length(v.Normal) - 1.0f) < 1e-5f);   // false for NaN
        for (size_t i = 6; i < 9; ++i) CheckNormal(mesh, i, kUp);
    }
}

TEST_CASE("OBJImporter: opposite faces that cancel out keep their face normals") {
    auto mesh = ImportOBJ(kFold + "s 1\nf 1 2 3\nf 1 3 2\n");
    REQUIRE(mesh->GetVertexCount() == 6);
    for (size_t i = 0; i < 3; ++i) CheckNormal(mesh, i, kUp);
    for (size_t i = 3; i < 6; ++i) CheckNormal(mesh, i, -kUp);
}

TEST_CASE("OBJImporter: rounding left over from cancelling faces is not a direction") {
    auto mesh = ImportOBJ("v 1.567 -0.492 0.010\nv 0.951 1.655 0.353\nv -0.325 -0.637 0.589\n"
                          "s 1\nf 1 2 3\nf 2 1 3\n");
    REQUIRE(mesh->GetVertexCount() == 6);
    const auto& v = mesh->GetVertices();
    const glm::vec3 front = glm::normalize(glm::cross(v[1].Position - v[0].Position, v[2].Position - v[0].Position));
    for (size_t i = 0; i < 3; ++i) CheckNormal(mesh, i, front);
    for (size_t i = 3; i < 6; ++i) CheckNormal(mesh, i, -front);
}

TEST_CASE("OBJImporter: smooth normals do not depend on how quads are split") {
    auto cube = ImportOBJ("v -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\n"
                          "s 1\nf 1 4 3 2\nf 5 6 7 8\nf 1 2 6 5\nf 4 8 7 3\nf 1 5 8 4\nf 2 3 7 6\n");
    REQUIRE(cube->GetVertexCount() == 36);
    for (size_t i = 0; i < 36; ++i) CheckNormal(cube, i, glm::normalize(cube->GetVertices()[i].Position));

    std::string text;   // an open 8-sided cylinder around Y
    for (int i = 0; i < 8; ++i) {
        const float angle = glm::radians(45.0f * i);
        for (int y : { 0, 1 })
            text += "v " + std::to_string(std::cos(angle)) + " " + std::to_string(y) + " " + std::to_string(std::sin(angle)) + "\n";
    }
    text += "s 1\n";
    for (int i = 0; i < 8; ++i) {
        const int a = i * 2 + 1, b = (i + 1) % 8 * 2 + 1;   // bottom positions of this side
        text += "f " + std::to_string(a) + " " + std::to_string(a + 1) + " " + std::to_string(b + 1) + " " + std::to_string(b) + "\n";
    }
    auto cylinder = ImportOBJ(text);
    REQUIRE(cylinder->GetVertexCount() == 48);
    for (size_t i = 0; i < 48; ++i) {
        const glm::vec3 p = cylinder->GetVertices()[i].Position;
        CheckNormal(cylinder, i, glm::normalize(glm::vec3(p.x, 0, p.z)));
    }
}

TEST_CASE("OBJImporter: a non-finite triangle does not disturb its smooth neighbours") {
    auto mesh = ImportOBJ(kFold + "v inf 0 0\ns 1\nf 1 2 5\nf 1 2 3\nf 1 4 2\n");
    REQUIRE(mesh->GetVertexCount() == 9);
    REQUIRE(std::isinf(mesh->GetVertices()[2].Position.x));
    CheckNormal(mesh, 3, kBlend1);
    CheckNormal(mesh, 4, kBlend2);
    CheckNormal(mesh, 6, kBlend1);
    CheckNormal(mesh, 8, kBlend2);
    for (const auto& v : mesh->GetVertices())
        CHECK(std::abs(glm::length(v.Normal) - 1.0f) < 1e-5f);
}

TEST_CASE("OBJImporter: a rounded zero-area triangle does not disturb its smooth neighbours") {
    // 4 1 5 lie on one line, but not exactly once rounded to float; the angle at 1 is 180 degrees.
    auto mesh = ImportOBJ("v 0.1 0.1 0.7\nv 0.1 0.1 1.7\nv 1.1 0.1 0.7\nv 0 -0.1 0.4\nv 0.3 0.5 1.3\n"
                          "s 1\nf 1 2 3\nf 4 1 5\n");
    REQUIRE(mesh->GetVertexCount() == 6);
    for (size_t i = 0; i < 3; ++i) CheckNormal(mesh, i, kUp);
}

TEST_CASE("OBJImporter: an out-of-range position drops the whole triangle") {
    auto mesh = ImportOBJ(kFold + "f 1 2 99\nf 1 4 2\n");
    REQUIRE(mesh->GetVertexCount() == 3);
    CheckVec(mesh->GetVertices()[0].Position, { 0, 0, 0 });
    CheckVec(mesh->GetVertices()[1].Position, { 0, 2, 0 });
    CheckVec(mesh->GetVertices()[2].Position, { 0, 0, 1 });
    for (size_t i = 0; i < 3; ++i) CheckNormal(mesh, i, kRight);
}

TEST_CASE("OBJImporter: faces with fewer than three vertices are ignored") {
    auto mesh = ImportOBJ(kFold + "f 1 2\nf 1 4 2\n");
    REQUIRE(mesh->GetVertexCount() == 3);
    for (size_t i = 0; i < 3; ++i) CheckNormal(mesh, i, kRight);
}

TEST_CASE("OBJImporter: a quad becomes two triangles facing the same way") {
    for (const char* smoothing : { "s 0\n", "s 1\n" }) {
        CAPTURE(smoothing);
        auto mesh = ImportOBJ("v 0 0 0\nv 0 0 1\nv 1 0 1\nv 1 0 0\n" + std::string(smoothing) + "f 1 2 3 4\n");
        REQUIRE(mesh->GetVertexCount() == 6);
        for (size_t i = 0; i < 6; ++i) CheckNormal(mesh, i, kUp);
    }
}

TEST_CASE("OBJImporter: a missing or empty file fails with a message") {
    TempDir dir;
    for (const auto& path : { dir.Path() / "missing.obj", dir.Write("empty.obj", "") }) {
        const ImportResult result = OBJImporter().Import(ImportContext(path));
        CHECK_FALSE(result.IsSuccess());
        CHECK_FALSE(result.GetMessage().empty());
        CHECK(result.GetAsset() == nullptr);
    }
}
