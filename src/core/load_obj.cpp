#include "loaders.h"
#include "text.h"

#include <cstring>

namespace cadthumbs {

bool loadObj(Bytes data, Mesh& mesh, std::string& error)
{
    const char* p = reinterpret_cast<const char*>(data.data());
    const char* end = p + data.size();
    std::vector<std::uint32_t> corners; // indices of the face being read

    while (p < end) {
        const char* eol = static_cast<const char*>(std::memchr(p, '\n', static_cast<std::size_t>(end - p)));
        if (!eol) eol = end;
        const char* line = text::skipSpace(p, eol);

        if (eol - line > 2 && line[0] == 'v' && text::isSpace(line[1])) {
            const char* q = line + 1;
            float xyz[3];
            if (text::parseFloat(q, eol, xyz[0]) && text::parseFloat(q, eol, xyz[1]) && text::parseFloat(q, eol, xyz[2]))
                mesh.positions.insert(mesh.positions.end(), xyz, xyz + 3);
        } else if (eol - line > 2 && line[0] == 'f' && text::isSpace(line[1])) {
            const char* q = line + 1;
            const long long count = static_cast<long long>(mesh.vertexCount());
            corners.clear();
            for (;;) {
                long long index;
                if (!text::parseInt(q, eol, index)) break;
                // "v/vt/vn": only the first number matters to us
                while (q < eol && !text::isSpace(*q)) ++q;
                // negative indices count back from the last vertex read so far
                if (index < 0) index += count + 1;
                if (index >= 1 && index <= count) corners.push_back(static_cast<std::uint32_t>(index - 1));
            }
            // polygons are fanned; fine for the convex faces CAD tools write
            for (std::size_t i = 2; i < corners.size(); ++i) {
                mesh.indices.push_back(corners[0]);
                mesh.indices.push_back(corners[i - 1]);
                mesh.indices.push_back(corners[i]);
            }
        }
        p = eol + 1;
    }

    // OBJ has no fixed convention; Y-up is what DCC tools and scanners write.
    mesh.yUp = true;
    if (mesh.indices.empty()) {
        error = "no faces in OBJ file";
        return false;
    }
    return true;
}

} // namespace cadthumbs
