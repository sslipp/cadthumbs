#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cadthumbs {

// Triangle mesh as handed from the loaders to the renderer.
//
// `indices` may be empty, in which case every three consecutive vertices form
// a triangle (that is what STL gives us, and re-indexing millions of facets
// just to draw a thumbnail would be wasted work).
struct Mesh {
    std::vector<float> positions;       // x, y, z per vertex
    std::vector<float> normals;         // optional, x, y, z per vertex
    std::vector<std::uint8_t> colors;   // optional, sRGB r, g, b per vertex
    std::vector<std::uint32_t> indices; // optional, three per triangle
    bool yUp = false;                   // the source format treats +Y as up

    std::size_t vertexCount() const { return positions.size() / 3; }
    std::size_t triangleCount() const
    {
        return (indices.empty() ? vertexCount() : indices.size()) / 3;
    }
    bool empty() const { return triangleCount() == 0; }
};

// Fills in per-vertex normals for meshes that came without any, so curved
// surfaces do not look faceted. Triangle soups are welded first; above
// `weldLimit` triangles that is skipped and the mesh stays flat shaded (dense
// meshes look smooth at thumbnail size anyway).
void computeSmoothNormals(Mesh& mesh, std::size_t weldLimit = 400000);

// Drops triangles that reference vertices which do not exist or contain
// NaN/Inf coordinates. Returns false if nothing drawable is left.
bool sanitize(Mesh& mesh);

} // namespace cadthumbs
