#include "render.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstring>

// A small deferred software rasteriser.
//
// Thumbnails are produced inside Explorer's surrogate process, where there is
// no guarantee of a usable GPU context and where a driver hiccup would take
// every other thumbnail down with it. Plain CPU rendering of a few hundred
// pixels is fast enough and has no moving parts.
//
// Passes: rasterise into a depth/normal/albedo buffer at 2-4x the requested
// size, light it, find outline and crease pixels, then box-filter down.

namespace cadthumbs {

namespace {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline Vec3 operator-(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 operator*(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline Vec3 normalize(Vec3 a)
{
    const float length = std::sqrt(dot(a, a));
    return length > 0 ? a * (1.0f / length) : a;
}
inline Vec3 load(const float* p) { return { p[0], p[1], p[2] }; }

struct Pixel {
    float z;
    std::int8_t nx, ny, nz; // view-space normal, facing the camera
    std::uint8_t r, g, b;   // albedo while rasterising, lit colour afterwards
};

constexpr float kEmpty = -FLT_MAX;

struct ColorTables {
    std::array<float, 256> toLinear;
    std::array<std::uint8_t, 4097> toSrgb;

    ColorTables()
    {
        for (int i = 0; i < 256; ++i) {
            const float c = i / 255.0f;
            toLinear[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        for (int i = 0; i <= 4096; ++i) {
            const float c = i / 4096.0f;
            const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
            toSrgb[i] = static_cast<std::uint8_t>(std::clamp(s * 255.0f + 0.5f, 0.0f, 255.0f));
        }
    }

    std::uint8_t encode(float linear) const
    {
        return toSrgb[static_cast<int>(std::clamp(linear, 0.0f, 1.0f) * 4096.0f)];
    }
};

const ColorTables& tables()
{
    static const ColorTables t;
    return t;
}

Vec3 viewDirection(View view)
{
    switch (view) {
    case View::IsoLeft: return normalize({ -1.0f, -1.0f, 0.8f });
    case View::Front: return { 0, -1, 0 };
    case View::Top: return { 0, 0, 1 };
    case View::Right: return { 1, 0, 0 };
    default: return normalize({ 1.0f, -1.0f, 0.8f });
    }
}

// Camera axes expressed in model coordinates.
struct Camera {
    Vec3 right, up, toEye;
    Vec3 worldUp; // the scene's "up", for the sky/ground ambient term
};

Camera makeCamera(View view, bool yUp)
{
    const Vec3 toEye = viewDirection(view);
    const Vec3 reference = std::fabs(toEye.z) > 0.99f ? Vec3 { 0, 1, 0 } : Vec3 { 0, 0, 1 };
    const Vec3 right = normalize(cross(reference, toEye));
    const Vec3 up = cross(toEye, right);

    Camera camera { right, up, toEye, { 0, 0, 1 } };
    if (yUp) {
        // The scene is Z-up. A Y-up model is stood upright by the rotation
        // (x, y, z) -> (x, -z, y); folding its inverse into the axes saves
        // touching every vertex.
        const auto toModel = [](Vec3 v) { return Vec3 { v.x, v.z, -v.y }; };
        camera.right = toModel(right);
        camera.up = toModel(up);
        camera.toEye = toModel(toEye);
        camera.worldUp = toModel({ 0, 0, 1 });
    }
    return camera;
}

inline std::int8_t pack(float v) { return static_cast<std::int8_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f)); }

} // namespace

bool renderThumbnail(const Mesh& mesh, int size, const RenderSettings& settings, Image& out)
{
    const std::size_t vertices = mesh.vertexCount();
    const std::size_t triangles = mesh.triangleCount();
    if (size <= 0 || triangles == 0) return false;

    const Camera camera = makeCamera(settings.view, mesh.yUp);
    const float* positions = mesh.positions.data();

    // --- frame the model -------------------------------------------------
    float minX = FLT_MAX, minY = FLT_MAX, maxX = -FLT_MAX, maxY = -FLT_MAX, minZ = FLT_MAX, maxZ = -FLT_MAX;
    for (std::size_t i = 0; i < vertices; ++i) {
        const Vec3 p = load(positions + i * 3);
        const float x = dot(p, camera.right), y = dot(p, camera.up), z = dot(p, camera.toEye);
        minX = std::min(minX, x); maxX = std::max(maxX, x);
        minY = std::min(minY, y); maxY = std::max(maxY, y);
        minZ = std::min(minZ, z); maxZ = std::max(maxZ, z);
    }
    const float extent = std::max(maxX - minX, maxY - minY);
    if (!(extent > 0) || !std::isfinite(extent)) return false;

    // Supersample harder at small sizes, where every pixel counts.
    const int ss = size <= 128 ? 4 : size <= 384 ? 3 : 2;
    const int W = size * ss;
    const float margin = 0.045f;
    const float scale = W * (1.0f - 2.0f * margin) / extent; // pixels per model unit
    const float offsetX = W * 0.5f - (minX + maxX) * 0.5f * scale;
    const float offsetY = W * 0.5f + (minY + maxY) * 0.5f * scale;
    const float diagonal = std::sqrt((maxX - minX) * (maxX - minX) + (maxY - minY) * (maxY - minY) +
                                     (maxZ - minZ) * (maxZ - minZ));

    std::vector<Pixel> buffer(static_cast<std::size_t>(W) * W);
    for (Pixel& px : buffer) px.z = kEmpty;

    // --- rasterise -------------------------------------------------------
    const bool indexed = !mesh.indices.empty();
    const bool smooth = mesh.normals.size() == vertices * 3;
    const bool colored = settings.useFileColors && mesh.colors.size() == vertices * 3;
    const float creaseCos = 0.70f; // ~45 degrees
    const float base[3] = {
        static_cast<float>((settings.modelColor >> 16) & 0xff),
        static_cast<float>((settings.modelColor >> 8) & 0xff),
        static_cast<float>(settings.modelColor & 0xff),
    };

    for (std::size_t t = 0; t < triangles; ++t) {
        std::size_t idx[3];
        for (int k = 0; k < 3; ++k) idx[k] = indexed ? mesh.indices[t * 3 + k] : t * 3 + k;

        const Vec3 p0 = load(positions + idx[0] * 3);
        const Vec3 p1 = load(positions + idx[1] * 3);
        const Vec3 p2 = load(positions + idx[2] * 3);

        float sx[3], sy[3], sz[3];
        const Vec3 corners[3] = { p0, p1, p2 };
        for (int k = 0; k < 3; ++k) {
            sx[k] = dot(corners[k], camera.right) * scale + offsetX;
            sy[k] = offsetY - dot(corners[k], camera.up) * scale;
            sz[k] = dot(corners[k], camera.toEye);
        }

        const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
        if (std::fabs(area) < 1e-10f) continue; // edge-on or degenerate

        const int x0 = std::max(0, static_cast<int>(std::ceil(std::min({ sx[0], sx[1], sx[2] }) - 0.5f)));
        const int x1 = std::min(W - 1, static_cast<int>(std::floor(std::max({ sx[0], sx[1], sx[2] }) - 0.5f)));
        const int y0 = std::max(0, static_cast<int>(std::ceil(std::min({ sy[0], sy[1], sy[2] }) - 0.5f)));
        const int y1 = std::min(W - 1, static_cast<int>(std::floor(std::max({ sy[0], sy[1], sy[2] }) - 0.5f)));
        if (x0 > x1 || y0 > y1) continue;

        const Vec3 faceNormal = normalize(cross(p1 - p0, p2 - p0));
        // Both sides get lit: CAD exports are full of flipped faces and open
        // shells, and a black hole in a thumbnail helps nobody.
        const bool flip = dot(faceNormal, camera.toEye) < 0;

        float n[3][3];
        for (int k = 0; k < 3; ++k) {
            Vec3 normal = faceNormal;
            if (smooth) {
                const Vec3 vn = load(mesh.normals.data() + idx[k] * 3);
                const float agreement = dot(vn, faceNormal);
                // Follow the vertex normal on smooth surfaces but keep hard
                // edges hard; the sign test copes with inverted winding.
                if (agreement > creaseCos) normal = vn;
                else if (agreement < -creaseCos) normal = vn * -1.0f;
            }
            if (flip) normal = normal * -1.0f;
            n[k][0] = dot(normal, camera.right);
            n[k][1] = dot(normal, camera.up);
            n[k][2] = dot(normal, camera.toEye);
        }

        float c[3][3];
        for (int k = 0; k < 3; ++k)
            for (int j = 0; j < 3; ++j) c[k][j] = colored ? mesh.colors[idx[k] * 3 + j] : base[j];

        // Barycentric weights are linear in x and y; set up the increments.
        const float inv = 1.0f / area;
        const float w0dx = -(sy[2] - sy[1]) * inv, w0dy = (sx[2] - sx[1]) * inv;
        const float w1dx = -(sy[0] - sy[2]) * inv, w1dy = (sx[0] - sx[2]) * inv;
        const float startX = x0 + 0.5f, startY = y0 + 0.5f;
        float w0row = ((sx[2] - sx[1]) * (startY - sy[1]) - (sy[2] - sy[1]) * (startX - sx[1])) * inv;
        float w1row = ((sx[0] - sx[2]) * (startY - sy[2]) - (sy[0] - sy[2]) * (startX - sx[2])) * inv;

        for (int y = y0; y <= y1; ++y, w0row += w0dy, w1row += w1dy) {
            float w0 = w0row, w1 = w1row;
            Pixel* row = buffer.data() + static_cast<std::size_t>(y) * W;
            for (int x = x0; x <= x1; ++x, w0 += w0dx, w1 += w1dx) {
                const float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                const float z = w0 * sz[0] + w1 * sz[1] + w2 * sz[2];
                Pixel& px = row[x];
                if (z <= px.z) continue;

                float nx = w0 * n[0][0] + w1 * n[1][0] + w2 * n[2][0];
                float ny = w0 * n[0][1] + w1 * n[1][1] + w2 * n[2][1];
                float nz = w0 * n[0][2] + w1 * n[1][2] + w2 * n[2][2];
                const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (length > 0) { nx /= length; ny /= length; nz /= length; }

                px.z = z;
                px.nx = pack(nx);
                px.ny = pack(ny);
                px.nz = pack(nz);
                px.r = static_cast<std::uint8_t>(w0 * c[0][0] + w1 * c[1][0] + w2 * c[2][0] + 0.5f);
                px.g = static_cast<std::uint8_t>(w0 * c[0][1] + w1 * c[1][1] + w2 * c[2][1] + 0.5f);
                px.b = static_cast<std::uint8_t>(w0 * c[0][2] + w1 * c[1][2] + w2 * c[2][2] + 0.5f);
            }
        }
    }

    // --- outlines --------------------------------------------------------
    // Done on the geometry buffer before lighting: a pixel is an edge when
    // its neighbour is background, sits at a clearly different depth, or
    // faces a clearly different way.
    std::vector<std::uint8_t> edge;
    if (settings.edges) {
        std::vector<std::uint8_t> raw(buffer.size(), 0);
        const float pixelSize = 1.0f / scale;
        const float depthSlack = diagonal * 0.004f;
        const float creaseDot = 0.74f * 127.0f * 127.0f; // ~42 degrees, in packed units

        const auto compare = [&](std::size_t a, std::size_t b) {
            const Pixel& pa = buffer[a];
            const Pixel& pb = buffer[b];
            const bool hasA = pa.z != kEmpty, hasB = pb.z != kEmpty;
            if (!hasA && !hasB) return;
            if (hasA != hasB) {
                raw[hasA ? a : b] = 1;
                return;
            }
            // A sloped surface legitimately changes depth from one pixel to
            // the next; allow for that before calling it a step.
            const float facing = std::max(std::min(pa.nz, pb.nz) / 127.0f, 0.12f);
            const float slope = std::sqrt(std::max(0.0f, 1.0f - facing * facing)) / facing;
            const float step = std::fabs(pa.z - pb.z);
            if (step > pixelSize * slope * 2.5f + depthSlack) {
                raw[pa.z > pb.z ? a : b] = 1; // the outline belongs to the nearer surface
            } else if (pa.nx * pb.nx + pa.ny * pb.ny + pa.nz * pb.nz < creaseDot) {
                raw[a] = 1;
            }
        };

        for (int y = 0; y < W; ++y) {
            for (int x = 0; x < W; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * W + x;
                if (x + 1 < W) compare(i, i + 1);
                if (y + 1 < W) compare(i, i + W);
            }
        }

        // Thicken to roughly one output pixel so the line survives the
        // downsample instead of fading to grey.
        edge.assign(buffer.size(), 0);
        const int reach = ss >= 3 ? 1 : 0;
        for (int y = 0; y < W; ++y) {
            for (int x = 0; x < W; ++x) {
                if (!raw[static_cast<std::size_t>(y) * W + x]) continue;
                for (int dy = -reach; dy <= reach; ++dy) {
                    for (int dx = -reach; dx <= reach; ++dx) {
                        const int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= W || ny >= W) continue;
                        const std::size_t j = static_cast<std::size_t>(ny) * W + nx;
                        if (buffer[j].z != kEmpty) edge[j] = 1;
                    }
                }
            }
        }
    }

    // --- lighting --------------------------------------------------------
    const ColorTables& lut = tables();
    const Vec3 key = normalize({ -0.42f, 0.58f, 0.70f });
    const Vec3 fill = normalize({ 0.75f, 0.05f, 0.45f });
    const Vec3 half = normalize({ key.x, key.y, key.z + 1.0f });
    const Vec3 skyUp = { dot(camera.worldUp, camera.right), dot(camera.worldUp, camera.up), dot(camera.worldUp, camera.toEye) };

    for (std::size_t i = 0; i < buffer.size(); ++i) {
        Pixel& px = buffer[i];
        if (px.z == kEmpty) continue;
        const Vec3 normal = { px.nx / 127.0f, px.ny / 127.0f, px.nz / 127.0f };

        const float sky = 0.5f + 0.5f * dot(normal, skyUp);
        const float ambient = 0.17f + 0.15f * sky;
        const float diffuse = 0.66f * std::max(0.0f, dot(normal, key)) + 0.20f * std::max(0.0f, dot(normal, fill));
        const float specular = 0.10f * std::pow(std::max(0.0f, dot(normal, half)), 28.0f);
        float light = ambient + diffuse;

        float rgb[3] = { lut.toLinear[px.r] * light + specular, lut.toLinear[px.g] * light + specular,
                         lut.toLinear[px.b] * light + specular };
        if (!edge.empty() && edge[i])
            for (float& v : rgb) v = v * 0.16f + 0.004f; // ink, tinted by the surface underneath

        px.r = lut.encode(rgb[0]);
        px.g = lut.encode(rgb[1]);
        px.b = lut.encode(rgb[2]);
    }

    // --- resolve ---------------------------------------------------------
    out.size = size;
    out.bgra.assign(static_cast<std::size_t>(size) * size * 4, 0);
    const float samples = static_cast<float>(ss * ss);
    const float bg[3] = { lut.toLinear[(settings.background >> 16) & 0xff], lut.toLinear[(settings.background >> 8) & 0xff],
                          lut.toLinear[settings.background & 0xff] };

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float sum[3] = { 0, 0, 0 };
            int covered = 0;
            for (int sy2 = 0; sy2 < ss; ++sy2) {
                const Pixel* row = buffer.data() + static_cast<std::size_t>(y * ss + sy2) * W + static_cast<std::size_t>(x) * ss;
                for (int sx2 = 0; sx2 < ss; ++sx2) {
                    const Pixel& px = row[sx2];
                    if (px.z == kEmpty) continue;
                    sum[0] += lut.toLinear[px.r];
                    sum[1] += lut.toLinear[px.g];
                    sum[2] += lut.toLinear[px.b];
                    ++covered;
                }
            }

            std::uint8_t* dst = &out.bgra[(static_cast<std::size_t>(y) * size + x) * 4];
            const float alpha = covered / samples;
            if (settings.transparent) {
                if (covered == 0) continue;
                // premultiplied: colour is averaged over all samples, covered or not
                const auto a = static_cast<std::uint8_t>(alpha * 255.0f + 0.5f);
                const std::uint8_t r = lut.encode(sum[0] / covered), g = lut.encode(sum[1] / covered), b = lut.encode(sum[2] / covered);
                dst[0] = static_cast<std::uint8_t>(b * a / 255);
                dst[1] = static_cast<std::uint8_t>(g * a / 255);
                dst[2] = static_cast<std::uint8_t>(r * a / 255);
                dst[3] = a;
            } else {
                const float rest = (samples - covered) / samples;
                dst[0] = lut.encode(sum[2] / samples + bg[2] * rest);
                dst[1] = lut.encode(sum[1] / samples + bg[1] * rest);
                dst[2] = lut.encode(sum[0] / samples + bg[0] * rest);
                dst[3] = 255;
            }
        }
    }
    return true;
}

} // namespace cadthumbs
