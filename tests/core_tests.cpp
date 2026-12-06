// Loader and renderer checks. No test framework, just a list of cases that
// print what went wrong; the process exit code is the number of failures.

#include "thumbnail.h"

#include "miniz.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace cadthumbs;

namespace {

int g_failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::printf("  FAILED %s:%d  %s\n", __FILE__, __LINE__, #condition); \
            ++g_failures;                                                       \
        }                                                                       \
    } while (0)

Bytes bytes(const std::string& text) { return { reinterpret_cast<const std::uint8_t*>(text.data()), text.size() }; }

// The twelve triangles of a unit cube.
const float kCube[12][9] = {
    { 0, 0, 0, 0, 1, 0, 1, 1, 0 }, { 0, 0, 0, 1, 1, 0, 1, 0, 0 }, { 0, 0, 1, 1, 0, 1, 1, 1, 1 }, { 0, 0, 1, 1, 1, 1, 0, 1, 1 },
    { 0, 0, 0, 1, 0, 0, 1, 0, 1 }, { 0, 0, 0, 1, 0, 1, 0, 0, 1 }, { 1, 0, 0, 1, 1, 0, 1, 1, 1 }, { 1, 0, 0, 1, 1, 1, 1, 0, 1 },
    { 1, 1, 0, 0, 1, 0, 0, 1, 1 }, { 1, 1, 0, 0, 1, 1, 1, 1, 1 }, { 0, 1, 0, 0, 0, 0, 0, 0, 1 }, { 0, 1, 0, 0, 0, 1, 0, 1, 1 },
};

std::string binaryStl()
{
    std::string out(84, '\0');
    const std::uint32_t count = 12;
    std::memcpy(out.data() + 80, &count, 4);
    for (const auto& triangle : kCube) {
        char record[50] = {};
        std::memcpy(record + 12, triangle, 36);
        out.append(record, 50);
    }
    return out;
}

std::string asciiStl()
{
    std::string out = "solid cube\n";
    char line[160];
    for (const auto& t : kCube) {
        out += " facet normal 0 0 0\n  outer loop\n";
        for (int v = 0; v < 3; ++v) {
            std::snprintf(line, sizeof line, "   vertex %g %g %g\n", t[v * 3], t[v * 3 + 1], t[v * 3 + 2]);
            out += line;
        }
        out += "  endloop\n endfacet\n";
    }
    return out + "endsolid cube\n";
}

const char kCubeObj[] =
    "# cube\n"
    "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nv 1 0 1\nv 1 1 1\nv 0 1 1\n"
    "vn 0 0 1\n"
    "f 1 4 3 2\nf 5//1 6//1 7//1 8//1\nf 1 2 6 5\nf 2 3 7 6\nf 3 4 8 7\nf -5 -8 -4 -1\n";

const char kCubePly[] =
    "ply\nformat ascii 1.0\ncomment made by hand\n"
    "element vertex 8\nproperty float x\nproperty float y\nproperty float z\n"
    "property uchar red\nproperty uchar green\nproperty uchar blue\n"
    "element face 6\nproperty list uchar int vertex_indices\nend_header\n"
    "0 0 0 255 0 0\n1 0 0 255 0 0\n1 1 0 255 0 0\n0 1 0 255 0 0\n"
    "0 0 1 0 0 255\n1 0 1 0 0 255\n1 1 1 0 0 255\n0 1 1 0 0 255\n"
    "4 0 3 2 1\n4 4 5 6 7\n4 0 1 5 4\n4 1 2 6 5\n4 2 3 7 6\n4 3 0 4 7\n";

const char kModel3mf[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<model unit=\"millimeter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
    " <resources>\n"
    "  <object id=\"1\" type=\"model\"><mesh>\n"
    "   <vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"10\" y=\"0\" z=\"0\"/>"
    "<vertex x=\"0\" y=\"10\" z=\"0\"/><vertex x=\"0\" y=\"0\" z=\"10\"/></vertices>\n"
    "   <triangles><triangle v1=\"0\" v2=\"2\" v3=\"1\"/><triangle v1=\"0\" v2=\"1\" v3=\"3\"/>"
    "<triangle v1=\"1\" v2=\"2\" v3=\"3\"/><triangle v1=\"0\" v2=\"3\" v3=\"2\"/></triangles>\n"
    "  </mesh></object>\n"
    "  <object id=\"2\" type=\"model\"><components>"
    "<component objectid=\"1\"/><component objectid=\"1\" transform=\"1 0 0 0 1 0 0 0 1 20 0 0\"/>"
    "</components></object>\n"
    " </resources>\n"
    " <build><item objectid=\"2\"/><item objectid=\"1\" transform=\"1 0 0 0 1 0 0 0 1 0 30 0\"/></build>\n"
    "</model>\n";

std::string make3mf()
{
    mz_zip_archive zip {};
    mz_zip_writer_init_heap(&zip, 0, 0);
    const char types[] = "<?xml version=\"1.0\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"/>";
    const char rels[] =
        "<?xml version=\"1.0\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" "
        "Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>";
    mz_zip_writer_add_mem(&zip, "[Content_Types].xml", types, sizeof types - 1, MZ_DEFAULT_COMPRESSION);
    mz_zip_writer_add_mem(&zip, "_rels/.rels", rels, sizeof rels - 1, MZ_DEFAULT_COMPRESSION);
    mz_zip_writer_add_mem(&zip, "3D/3dmodel.model", kModel3mf, sizeof kModel3mf - 1, MZ_DEFAULT_COMPRESSION);
    void* data = nullptr;
    std::size_t size = 0;
    mz_zip_writer_finalize_heap_archive(&zip, &data, &size);
    std::string out(static_cast<const char*>(data), size);
    mz_free(data);
    mz_zip_writer_end(&zip);
    return out;
}

CadThumbsSettings settings()
{
    CadThumbsSettings s {};
    s.modelColor = 0x8CA0B6;
    s.useFileColors = 1;
    s.edges = 1;
    s.transparent = 1;
    s.background = 0xFFFFFF;
    return s;
}

void testStl()
{
    std::puts("stl");
    Mesh mesh;
    std::string error;
    CHECK(loadStl(bytes(binaryStl()), mesh, error));
    CHECK(mesh.triangleCount() == 12);

    Mesh ascii;
    CHECK(loadStl(bytes(asciiStl()), ascii, error));
    CHECK(ascii.triangleCount() == 12);

    // binary files are allowed to start with "solid"
    std::string tricky = binaryStl();
    std::memcpy(tricky.data(), "solid looks like text", 21);
    Mesh third;
    CHECK(loadStl(bytes(tricky), third, error));
    CHECK(third.triangleCount() == 12);

    Mesh none;
    CHECK(!loadStl(bytes("this is not a model"), none, error));
    CHECK(!error.empty());

    // a file cut off in the middle still gives the triangles that made it
    const std::string cut = binaryStl().substr(0, 84 + 50 * 7 + 20);
    Mesh partial;
    CHECK(loadStl(bytes(cut), partial, error));
    CHECK(partial.triangleCount() == 7);
}

void testObj()
{
    std::puts("obj");
    Mesh mesh;
    std::string error;
    CHECK(loadObj(bytes(kCubeObj), mesh, error));
    CHECK(mesh.vertexCount() == 8);
    CHECK(mesh.triangleCount() == 12);
    CHECK(mesh.yUp);
}

void testPly()
{
    std::puts("ply");
    Mesh mesh;
    std::string error;
    CHECK(loadPly(bytes(kCubePly), mesh, error));
    CHECK(mesh.vertexCount() == 8);
    CHECK(mesh.triangleCount() == 12);
    CHECK(mesh.colors.size() == 24);
    CHECK(mesh.colors[0] == 255 && mesh.colors[2] == 0);

    // the same thing as binary little endian
    std::string binary = "ply\nformat binary_little_endian 1.0\nelement vertex 3\nproperty float x\nproperty float y\n"
                         "property float z\nelement face 1\nproperty list uchar uint vertex_indices\nend_header\n";
    const float vertices[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    binary.append(reinterpret_cast<const char*>(vertices), sizeof vertices);
    binary.push_back(3);
    const std::uint32_t indices[3] = { 0, 1, 2 };
    binary.append(reinterpret_cast<const char*>(indices), sizeof indices);
    Mesh small;
    CHECK(loadPly(bytes(binary), small, error));
    CHECK(small.triangleCount() == 1);

    Mesh cloud;
    CHECK(!loadPly(bytes("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\nproperty float z\n"
                         "end_header\n0 0 0\n"),
                   cloud, error));
}

void test3mf()
{
    std::puts("3mf");
    const std::string file = make3mf();
    Mesh mesh;
    std::string error;
    CHECK(load3mf(bytes(file), mesh, error));
    // object 2 is two copies of the tetrahedron, plus one more placed directly
    CHECK(mesh.triangleCount() == 12);

    float maxX = 0, maxY = 0;
    for (std::size_t i = 0; i < mesh.positions.size(); i += 3) {
        maxX = std::max(maxX, mesh.positions[i]);
        maxY = std::max(maxY, mesh.positions[i + 1]);
    }
    CHECK(maxX == 30.0f); // the component moved by 20
    CHECK(maxY == 40.0f); // the build item moved by 30

    Mesh broken;
    CHECK(!load3mf(bytes("PK\x03\x04 not really a zip"), broken, error));
}

void testDetect()
{
    std::puts("detect");
    const std::string stl = binaryStl();
    CHECK(detectFormat(L"C:\\parts\\Bracket.STL", bytes(stl)) == Format::Stl);
    CHECK(detectFormat(L"a.stp", bytes("ISO-10303-21;")) == Format::Step);
    CHECK(detectFormat(L"a.IGS", bytes("")) == Format::Iges);
    CHECK(detectFormat(L"a.3mf", bytes(make3mf())) == Format::ThreeMf);
    CHECK(detectFormat(L"a.txt", bytes("hello")) == Format::Unknown || detectFormat(L"a.txt", bytes("hello")) == Format::Stl);
    // no usable name: fall back on the contents
    CHECK(detectFormat(nullptr, bytes("ISO-10303-21;\nHEADER;")) == Format::Step);
    CHECK(detectFormat(nullptr, bytes(kCubePly)) == Format::Ply);
    CHECK(detectFormat(L"", bytes(make3mf())) == Format::ThreeMf);
}

void testRender()
{
    std::puts("render");
    const std::string stl = binaryStl();
    Image image;
    std::string error;
    CHECK(makeThumbnail(L"cube.stl", bytes(stl), 96, settings(), image, error));
    CHECK(image.size == 96);
    CHECK(image.bgra.size() == 96u * 96u * 4u);

    std::size_t covered = 0;
    bool premultiplied = true;
    for (std::size_t i = 0; i < image.bgra.size(); i += 4) {
        const std::uint8_t a = image.bgra[i + 3];
        if (a > 200) ++covered;
        if (image.bgra[i] > a || image.bgra[i + 1] > a || image.bgra[i + 2] > a) premultiplied = false;
    }
    CHECK(premultiplied);
    CHECK(image.bgra[3] == 0);                         // the corner stays empty
    CHECK(covered > 96u * 96u / 4 && covered < 96u * 96u); // and the cube fills a good part of the frame

    // opaque background
    CadThumbsSettings solid = settings();
    solid.transparent = 0;
    solid.background = 0x102030;
    CHECK(makeThumbnail(L"cube.stl", bytes(stl), 64, solid, image, error));
    CHECK(image.bgra[0] == 0x30 && image.bgra[1] == 0x20 && image.bgra[2] == 0x10 && image.bgra[3] == 255);

    // every view produces something
    for (int view = 0; view <= CADTHUMBS_VIEW_RIGHT; ++view) {
        CadThumbsSettings s = settings();
        s.view = view;
        CHECK(makeThumbnail(L"cube.stl", bytes(stl), 48, s, image, error));
    }

    // vertex colours reach the picture: the PLY cube is red below, blue on top
    CHECK(makeThumbnail(L"cube.ply", bytes(kCubePly), 64, settings(), image, error));
    const std::uint8_t* top = &image.bgra[(20 * 64 + 32) * 4];
    CHECK(top[0] > top[2]); // blue over red

    // degenerate input must fail cleanly, not crash
    std::string flat(84 + 50, '\0');
    flat[80] = 1;
    CHECK(!makeThumbnail(L"flat.stl", bytes(flat), 64, settings(), image, error));
    CHECK(!makeThumbnail(L"empty.stl", {}, 64, settings(), image, error));
    CHECK(!makeThumbnail(L"junk.obj", bytes("nothing useful in here"), 64, settings(), image, error));

    // size limit applies to CAD formats only
    CadThumbsSettings limited = settings();
    limited.maxCadFileMb = 1;
    const std::string bigStep = "ISO-10303-21;" + std::string(2 * 1024 * 1024, ' ');
    CHECK(!makeThumbnail(L"big.step", bytes(bigStep), 64, limited, image, error));
    CHECK(error.find("limit") != std::string::npos);
}

} // namespace

int main()
{
    testStl();
    testObj();
    testPly();
    test3mf();
    testDetect();
    testRender();
    std::printf(g_failures ? "%d check(s) failed\n" : "all checks passed\n", g_failures);
    return g_failures;
}
