#include "Asset/Importers/OBJ/OBJImporter.hpp"
#include "Asset/Mesh/Mesh.hpp"
#include "Core/Log.hpp"

#include "glm/glm.hpp"

#define TINYOBJLOADER_IMPLEMENTATION
#include <tiny_obj_loader.h>

#include <cmath>
#include <exception>
#include <limits>
#include <unordered_map>

namespace Echelon {

    // Double: the squared length of a tiny triangle's cross product underflows in float.
    static glm::dvec3 FaceCross(const MeshVertex* tri) {
        const glm::dvec3 origin(tri[0].Position);
        return glm::cross(glm::dvec3(tri[1].Position) - origin, glm::dvec3(tri[2].Position) - origin);
    }

    static glm::vec3 NormalizeOr(const glm::dvec3& v, const glm::vec3& fallback) {
        const double length = glm::length(v);
        return length > 0.0 && std::isfinite(length) ? glm::vec3(v / length) : fallback;
    }

    // Thinner than the rounding of its float positions: the direction it faces is noise.
    static bool IsSliver(const MeshVertex* tri, double crossLength) {
        double longestEdge = 0.0, largestCoord = 0.0;
        for (int c = 0; c < 3; ++c) {
            const glm::dvec3 p(tri[c].Position);
            longestEdge  = glm::max(longestEdge, glm::distance(p, glm::dvec3(tri[(c + 1) % 3].Position)));
            largestCoord = glm::max(largestCoord, glm::max(std::abs(p.x), glm::max(std::abs(p.y), std::abs(p.z))));
        }
        return crossLength <= longestEdge * largestCoord * 2.0 * std::numeric_limits<float>::epsilon();
    }

    ImportResult OBJImporter::Import(const ImportContext& ctx) {
        const std::string path = ctx.GetPathString();

        // tinyobj resolves the .mtl sidecar relative to this directory; without it
        // an OBJ with a mtllib emits a spurious "material not found" warning.
        std::string baseDir = ctx.GetPath().parent_path().string();
        if (!baseDir.empty()) baseDir += "/";

        tinyobj::attrib_t                attrib;
        std::vector<tinyobj::shape_t>    shapes;
        std::vector<tinyobj::material_t> materials;
        std::string                      warn;
        std::string                      err;

        bool ok = false;
        try {
            // triangulate = true so quads/ngons become triangles.
            ok = tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err,
                                  path.c_str(), baseDir.empty() ? nullptr : baseDir.c_str());
        } catch (const std::exception& e) {
            ECHELON_LOG_ERROR("[OBJImporter] Exception loading '{}': {}", path, e.what());
            return ImportResult(std::string("Exception: ") + e.what());
        }

        if (!warn.empty())
            ECHELON_LOG_WARN("[OBJImporter] '{}': {}", path, warn);

        if (!ok) {
            ECHELON_LOG_ERROR("[OBJImporter] Failed to load '{}': {}", path,
                              err.empty() ? "unknown error" : err);
            return ImportResult(err.empty() ? "Failed to load OBJ" : err);
        }

        std::vector<MeshVertex> vertices;
        std::vector<uint32_t>   indices;
        vertices.reserve(attrib.vertices.size() / 3);

        const size_t vertexFloats   = attrib.vertices.size();
        const size_t normalFloats   = attrib.normals.size();
        const size_t texcoordFloats = attrib.texcoords.size();

        // Emit the single canonical vertex (Position/Normal/TexCoord) straight from the
        // OBJ. No shader-specific special-casing — the pipeline maps its declared inputs
        // onto this via reflection (see StandardVertex::FromReflection).
        //
        // Missing normals are computed. Smoothing groups span shapes: `s` and position
        // indices are file-wide, while `g`/`o` only name parts, so a per-shape average
        // would leave a seam where a smooth surface is split into parts.
        std::vector<uint64_t> smoothKeys;       // per vertex: position index << 32 | group (0 = flat)
        std::vector<uint32_t> smoothVertices;   // vertices still waiting for a smooth normal

        for (const auto& shape : shapes) {
            // Always whole triangles: tinyobj drops faces with fewer than 3 vertices.
            const auto& meshIndices = shape.mesh.indices;
            for (size_t i = 0; i + 2 < meshIndices.size(); i += 3) {
                const tinyobj::index_t* corners = &meshIndices[i];
                const uint32_t group = shape.mesh.smoothing_group_ids[i / 3];

                MeshVertex tri[3];
                bool hasNormal[3] = {};
                bool valid = true;
                for (int c = 0; c < 3; ++c) {
                    const tinyobj::index_t& idx = corners[c];
                    MeshVertex& v = tri[c];

                    const size_t vbase = static_cast<size_t>(idx.vertex_index) * 3;
                    if (idx.vertex_index < 0 || vbase + 2 >= vertexFloats) {
                        valid = false;
                        break;
                    }
                    v.Position = {
                        attrib.vertices[vbase + 0],
                        attrib.vertices[vbase + 1],
                        attrib.vertices[vbase + 2]
                    };

                    if (idx.normal_index >= 0 &&
                        static_cast<size_t>(idx.normal_index) * 3 + 2 < normalFloats) {
                        const size_t nbase = static_cast<size_t>(idx.normal_index) * 3;
                        v.Normal = { attrib.normals[nbase + 0],
                                     attrib.normals[nbase + 1],
                                     attrib.normals[nbase + 2] };
                        hasNormal[c] = true;
                    }

                    if (idx.texcoord_index >= 0 &&
                        static_cast<size_t>(idx.texcoord_index) * 2 + 1 < texcoordFloats) {
                        const size_t tbase = static_cast<size_t>(idx.texcoord_index) * 2;
                        v.TexCoord = { attrib.texcoords[tbase + 0],
                                       attrib.texcoords[tbase + 1] };
                    }
                }
                if (!valid) continue; // drop the whole triangle, or every later one is misaligned

                const glm::vec3 faceNormal = NormalizeOr(FaceCross(tri), { 0.0f, 0.0f, 1.0f });
                for (int c = 0; c < 3; ++c) {
                    const uint32_t vertex = static_cast<uint32_t>(vertices.size());
                    if (!hasNormal[c]) {
                        tri[c].Normal = faceNormal;
                        if (group != 0) smoothVertices.push_back(vertex);
                    }
                    smoothKeys.push_back(group == 0 ? 0 :
                        static_cast<uint64_t>(corners[c].vertex_index) << 32 | group);
                    indices.push_back(vertex);
                    vertices.push_back(tri[c]);
                }
            }
        }

        if (!smoothVertices.empty()) {
            // Face normals weighted by corner angle, so how a polygon was split into
            // triangles does not matter. xyz = sum, w = total weight.
            std::unordered_map<uint64_t, glm::dvec4> sums;
            for (size_t i = 0; i < vertices.size(); i += 3) {
                if (smoothKeys[i] == 0) continue;
                const MeshVertex* tri = &vertices[i];
                const glm::dvec3 cross = FaceCross(tri);
                const double length = glm::length(cross);
                if (!std::isfinite(length) || IsSliver(tri, length)) continue;
                for (size_t c = 0; c < 3; ++c) {
                    const glm::dvec3 corner(tri[c].Position);
                    const glm::dvec3 a = glm::dvec3(tri[(c + 1) % 3].Position) - corner;
                    const glm::dvec3 b = glm::dvec3(tri[(c + 2) % 3].Position) - corner;
                    const double angle = std::atan2(length, glm::dot(a, b));
                    sums.try_emplace(smoothKeys[i + c], 0.0).first->second += glm::dvec4(cross / length, 1.0) * angle;
                }
            }
            for (uint32_t vertex : smoothVertices) {
                const auto it = sums.find(smoothKeys[vertex]);
                if (it == sums.end()) continue;
                // Opposite faces cancel out up to rounding; those vertices keep their face normal.
                const glm::dvec3 sum(it->second);
                if (glm::length(sum) > 1e-6 * it->second.w)
                    vertices[vertex].Normal = glm::vec3(glm::normalize(sum));
            }
        }

        if (vertices.empty()) {
            ECHELON_LOG_ERROR("[OBJImporter] '{}' contained no usable geometry.", path);
            return ImportResult("OBJ contained no geometry");
        }

        auto mesh = CreateRef<Mesh>();
        mesh->SetData(std::move(vertices), std::move(indices));

        ECHELON_LOG_INFO("[OBJImporter] Loaded '{}' ({} vertices, {} indices).",
                         path, mesh->GetVertexCount(), mesh->GetIndexCount());
        return ImportResult(mesh);
    }

} // namespace Echelon
