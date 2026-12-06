#include "mesh.h"

#include <cmath>
#include <cstring>

namespace cadthumbs {

namespace {

// Merges vertices with identical coordinates. Exporters write shared corners
// with bit-identical floats, so an exact comparison is enough and a lot
// cheaper than a tolerance search.
void weld(Mesh& mesh)
{
    const std::size_t count = mesh.vertexCount();
    std::size_t capacity = 16;
    while (capacity < count * 2) capacity <<= 1;
    const std::size_t mask = capacity - 1;

    const std::uint32_t kEmpty = 0xffffffffu;
    std::vector<std::uint32_t> table(capacity, kEmpty);
    std::vector<float> unique;
    unique.reserve(count); // roughly a sixth of the corners survive, so this is plenty
    mesh.indices.resize(count);

    for (std::size_t i = 0; i < count; ++i) {
        std::uint32_t key[3];
        std::memcpy(key, &mesh.positions[i * 3], sizeof key);
        for (auto& k : key)
            if (k == 0x80000000u) k = 0; // -0.0 and +0.0 are the same place

        // Coordinates of machined parts are "round" numbers whose low mantissa
        // bits are all zero, so the hash has to mix properly or everything
        // lands in the same few buckets.
        std::uint64_t h = (static_cast<std::uint64_t>(key[0]) << 32 | key[1]) * 0x9E3779B97F4A7C15ull;
        h = (h ^ (h >> 32) ^ key[2]) * 0xC2B2AE3D27D4EB4Full;
        h ^= h >> 29;
        h *= 0x165667B19E3779F9ull;
        std::size_t slot = static_cast<std::size_t>(h >> 32) & mask;

        for (;;) {
            const std::uint32_t found = table[slot];
            if (found == kEmpty) {
                const auto index = static_cast<std::uint32_t>(unique.size() / 3);
                float p[3];
                std::memcpy(p, key, sizeof p);
                unique.insert(unique.end(), p, p + 3);
                table[slot] = index;
                mesh.indices[i] = index;
                break;
            }
            if (std::memcmp(&unique[found * 3], key, sizeof key) == 0) {
                mesh.indices[i] = found;
                break;
            }
            slot = (slot + 1) & mask;
        }
    }

    mesh.positions = std::move(unique);
}

} // namespace

void computeSmoothNormals(Mesh& mesh, std::size_t weldLimit)
{
    if (!mesh.normals.empty() || mesh.empty()) return;

    if (mesh.indices.empty()) {
        if (mesh.triangleCount() > weldLimit) return;
        weld(mesh);
    }

    const std::size_t vertices = mesh.vertexCount();
    std::vector<float> normals(vertices * 3, 0.0f);
    const float* p = mesh.positions.data();

    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const std::uint32_t ia = mesh.indices[t], ib = mesh.indices[t + 1], ic = mesh.indices[t + 2];
        if (ia >= vertices || ib >= vertices || ic >= vertices) continue;
        const float* a = p + ia * 3;
        const float* b = p + ib * 3;
        const float* c = p + ic * 3;
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
        const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        // not normalised on purpose: larger triangles get more say
        const float n[3] = { uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx };
        for (std::uint32_t i : { ia, ib, ic }) {
            normals[i * 3] += n[0];
            normals[i * 3 + 1] += n[1];
            normals[i * 3 + 2] += n[2];
        }
    }

    for (std::size_t i = 0; i < vertices; ++i) {
        float* n = &normals[i * 3];
        const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length > 0.0f) {
            n[0] /= length;
            n[1] /= length;
            n[2] /= length;
        }
    }
    mesh.normals = std::move(normals);
}

bool sanitize(Mesh& mesh)
{
    const std::size_t vertices = mesh.vertexCount();
    mesh.positions.resize(vertices * 3);
    if (!mesh.normals.empty() && mesh.normals.size() != vertices * 3) mesh.normals.clear();
    if (!mesh.colors.empty() && mesh.colors.size() != vertices * 3) mesh.colors.clear();

    // Non-finite coordinates would poison the bounding box. Rather than
    // rebuilding the arrays, park those vertices on a valid one.
    bool haveGood = false;
    float good[3] = { 0, 0, 0 };
    for (std::size_t i = 0; i < vertices && !haveGood; ++i) {
        const float* v = &mesh.positions[i * 3];
        if (std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2])) {
            std::memcpy(good, v, sizeof good);
            haveGood = true;
        }
    }
    if (!haveGood) return false;
    for (std::size_t i = 0; i < vertices; ++i) {
        float* v = &mesh.positions[i * 3];
        if (!(std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2])))
            std::memcpy(v, good, sizeof good);
    }

    if (!mesh.indices.empty()) {
        std::size_t kept = 0;
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const std::uint32_t a = mesh.indices[t], b = mesh.indices[t + 1], c = mesh.indices[t + 2];
            if (a >= vertices || b >= vertices || c >= vertices) continue;
            mesh.indices[kept++] = a;
            mesh.indices[kept++] = b;
            mesh.indices[kept++] = c;
        }
        mesh.indices.resize(kept);
    }
    return !mesh.empty();
}

} // namespace cadthumbs
