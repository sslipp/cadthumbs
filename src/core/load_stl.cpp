#include "loaders.h"
#include "text.h"

#include <cstring>

namespace cadthumbs {

namespace {

constexpr std::size_t kHeader = 80;
constexpr std::size_t kRecord = 50; // normal + 3 vertices + attribute word

std::uint32_t readU32(const std::uint8_t* p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool loadBinary(Bytes data, std::size_t triangles, Mesh& mesh)
{
    mesh.positions.resize(triangles * 9);
    const std::uint8_t* src = data.data() + kHeader + 4;
    float* dst = mesh.positions.data();
    for (std::size_t i = 0; i < triangles; ++i) {
        // skip the 12-byte normal; plenty of exporters leave it zeroed
        std::memcpy(dst, src + 12, 36);
        src += kRecord;
        dst += 9;
    }
    return triangles > 0;
}

bool loadAscii(Bytes data, Mesh& mesh)
{
    const char* p = reinterpret_cast<const char*>(data.data());
    const char* end = p + data.size();
    mesh.positions.reserve(data.size() / 28); // ~250 bytes of text per facet

    while (p < end) {
        const char* v = static_cast<const char*>(std::memchr(p, 'v', static_cast<std::size_t>(end - p)));
        if (!v) break;
        if (end - v < 6 || std::memcmp(v, "vertex", 6) != 0 || (v + 6 < end && !text::isSpace(v[6]))) {
            p = v + 1;
            continue;
        }
        p = v + 6;
        float xyz[3];
        if (text::parseFloat(p, end, xyz[0]) && text::parseFloat(p, end, xyz[1]) && text::parseFloat(p, end, xyz[2]))
            mesh.positions.insert(mesh.positions.end(), xyz, xyz + 3);
    }

    mesh.positions.resize(mesh.positions.size() / 9 * 9);
    return !mesh.positions.empty();
}

} // namespace

bool loadStl(Bytes data, Mesh& mesh, std::string& error)
{
    // Telling the two flavours apart is messier than it should be: binary
    // files are free to start with "solid" too. A binary file states its
    // triangle count, so if that matches the file size exactly we trust it.
    std::size_t declared = 0;
    bool sizeMatches = false;
    if (data.size() >= kHeader + 4) {
        declared = readU32(data.data() + kHeader);
        sizeMatches = data.size() == kHeader + 4 + declared * kRecord;
    }

    const std::size_t probe = data.size() < 1024 ? data.size() : 1024;
    const std::string_view head(reinterpret_cast<const char*>(data.data()), probe);
    const bool looksAscii = head.find("solid") != std::string_view::npos && head.find("facet") != std::string_view::npos;

    bool ok = false;
    if (sizeMatches && declared > 0) {
        ok = loadBinary(data, declared, mesh);
    } else if (looksAscii) {
        ok = loadAscii(data, mesh);
    } else if (data.size() >= kHeader + 4 + kRecord) {
        // truncated download or trailing junk: draw whatever is complete
        const std::size_t available = (data.size() - kHeader - 4) / kRecord;
        ok = loadBinary(data, declared < available ? declared : available, mesh);
    }

    if (!ok) error = "not a valid STL file";
    return ok;
}

} // namespace cadthumbs
