#include "loaders.h"
#include "text.h"

#include <cstring>
#include <string>
#include <vector>

namespace cadthumbs {

namespace {

enum class Type { Invalid, I8, U8, I16, U16, I32, U32, F32, F64 };

Type parseType(std::string_view s)
{
    if (s == "char" || s == "int8") return Type::I8;
    if (s == "uchar" || s == "uint8") return Type::U8;
    if (s == "short" || s == "int16") return Type::I16;
    if (s == "ushort" || s == "uint16") return Type::U16;
    if (s == "int" || s == "int32") return Type::I32;
    if (s == "uint" || s == "uint32") return Type::U32;
    if (s == "float" || s == "float32") return Type::F32;
    if (s == "double" || s == "float64") return Type::F64;
    return Type::Invalid;
}

std::size_t sizeOf(Type t)
{
    switch (t) {
    case Type::I8: case Type::U8: return 1;
    case Type::I16: case Type::U16: return 2;
    case Type::I32: case Type::U32: case Type::F32: return 4;
    case Type::F64: return 8;
    default: return 0;
    }
}

struct Property {
    std::string name;
    Type type = Type::Invalid;
    bool isList = false;
    Type countType = Type::Invalid;
};

struct Element {
    std::string name;
    std::size_t count = 0;
    std::vector<Property> properties;
};

// Sequential reader over the body, hiding the ASCII / binary difference.
class Body {
public:
    Body(const char* p, const char* end, bool ascii, bool bigEndian)
        : p_(p), end_(end), ascii_(ascii), swap_(bigEndian) {}

    bool read(Type type, double& out)
    {
        if (ascii_) return text::parseDouble(p_, end_, out);

        const std::size_t n = sizeOf(type);
        if (n == 0 || static_cast<std::size_t>(end_ - p_) < n) return false;
        unsigned char b[8];
        std::memcpy(b, p_, n);
        p_ += n;
        if (swap_)
            for (std::size_t i = 0; i < n / 2; ++i) std::swap(b[i], b[n - 1 - i]);

        switch (type) {
        case Type::I8: out = static_cast<std::int8_t>(b[0]); break;
        case Type::U8: out = b[0]; break;
        case Type::I16: { std::int16_t v; std::memcpy(&v, b, 2); out = v; break; }
        case Type::U16: { std::uint16_t v; std::memcpy(&v, b, 2); out = v; break; }
        case Type::I32: { std::int32_t v; std::memcpy(&v, b, 4); out = v; break; }
        case Type::U32: { std::uint32_t v; std::memcpy(&v, b, 4); out = v; break; }
        case Type::F32: { float v; std::memcpy(&v, b, 4); out = v; break; }
        case Type::F64: std::memcpy(&out, b, 8); break;
        default: return false;
        }
        return true;
    }

    // Skips `bytes` of binary data; only valid for fixed-size binary records.
    bool skip(std::size_t bytes)
    {
        if (static_cast<std::size_t>(end_ - p_) < bytes) return false;
        p_ += bytes;
        return true;
    }

    bool ascii() const { return ascii_; }

private:
    const char* p_;
    const char* end_;
    bool ascii_;
    bool swap_;
};

std::uint8_t toByte(double value, Type type)
{
    // colours are normally uchar, but float 0..1 shows up as well
    if (type == Type::F32 || type == Type::F64) value *= 255.0;
    return static_cast<std::uint8_t>(value < 0 ? 0 : value > 255 ? 255 : value + 0.5);
}

} // namespace

bool loadPly(Bytes data, Mesh& mesh, std::string& error)
{
    const char* begin = reinterpret_cast<const char*>(data.data());
    const char* end = begin + data.size();
    const char* p = begin;

    bool ascii = true;
    bool bigEndian = false;
    bool headerDone = false;
    std::vector<Element> elements;

    while (p < end && !headerDone) {
        const char* eol = static_cast<const char*>(std::memchr(p, '\n', static_cast<std::size_t>(end - p)));
        if (!eol) break;
        const char* q = p;
        const std::string_view keyword = text::nextToken(q, eol);

        if (keyword == "format") {
            const std::string_view kind = text::nextToken(q, eol);
            ascii = kind == "ascii";
            bigEndian = kind == "binary_big_endian";
        } else if (keyword == "element") {
            Element element;
            element.name = std::string(text::nextToken(q, eol));
            long long count = 0;
            text::parseInt(q, eol, count);
            element.count = count > 0 ? static_cast<std::size_t>(count) : 0;
            elements.push_back(std::move(element));
        } else if (keyword == "property" && !elements.empty()) {
            Property property;
            std::string_view type = text::nextToken(q, eol);
            if (type == "list") {
                property.isList = true;
                property.countType = parseType(text::nextToken(q, eol));
                type = text::nextToken(q, eol);
            }
            property.type = parseType(type);
            property.name = std::string(text::nextToken(q, eol));
            elements.back().properties.push_back(std::move(property));
        } else if (keyword == "end_header") {
            headerDone = true;
        }
        p = eol + 1;
    }

    if (!headerDone || begin + 3 > end || std::memcmp(begin, "ply", 3) != 0) {
        error = "not a valid PLY file";
        return false;
    }

    Body body(p, end, ascii, bigEndian);
    std::vector<std::uint32_t> corners;

    for (const Element& element : elements) {
        const bool isVertex = element.name == "vertex";
        const bool isFace = element.name == "face";

        if (!isVertex && !isFace && !body.ascii()) {
            // elements we do not care about can be skipped wholesale as long
            // as every record has the same size
            std::size_t record = 0;
            bool fixed = true;
            for (const Property& prop : element.properties) {
                if (prop.isList) fixed = false;
                record += sizeOf(prop.type);
            }
            if (fixed) {
                if (!body.skip(record * element.count)) break;
                continue;
            }
        }

        // column of each interesting vertex property, -1 when absent
        int col[6] = { -1, -1, -1, -1, -1, -1 };
        if (isVertex) {
            static const char* const names[6][2] = {
                { "x", "x" }, { "y", "y" }, { "z", "z" },
                { "red", "diffuse_red" }, { "green", "diffuse_green" }, { "blue", "diffuse_blue" },
            };
            for (std::size_t i = 0; i < element.properties.size(); ++i)
                for (int k = 0; k < 6; ++k)
                    if (element.properties[i].name == names[k][0] || element.properties[i].name == names[k][1])
                        col[k] = static_cast<int>(i);
            if (col[0] < 0 || col[1] < 0 || col[2] < 0) {
                error = "PLY vertices have no coordinates";
                return false;
            }
            mesh.positions.reserve(element.count * 3);
            if (col[3] >= 0 && col[4] >= 0 && col[5] >= 0) mesh.colors.reserve(element.count * 3);
        }
        const bool hasColor = isVertex && col[3] >= 0 && col[4] >= 0 && col[5] >= 0;

        bool truncated = false;
        for (std::size_t row = 0; row < element.count && !truncated; ++row) {
            float xyz[3] = { 0, 0, 0 };
            std::uint8_t rgb[3] = { 0, 0, 0 };

            for (std::size_t i = 0; i < element.properties.size(); ++i) {
                const Property& prop = element.properties[i];
                double value = 0;

                if (!prop.isList) {
                    if (!body.read(prop.type, value)) { truncated = true; break; }
                    if (isVertex) {
                        for (int k = 0; k < 3; ++k)
                            if (col[k] == static_cast<int>(i)) xyz[k] = static_cast<float>(value);
                        for (int k = 3; k < 6; ++k)
                            if (col[k] == static_cast<int>(i)) rgb[k - 3] = toByte(value, prop.type);
                    }
                    continue;
                }

                double n = 0;
                if (!body.read(prop.countType, n) || n < 0 || n > 1e6) { truncated = true; break; }
                const bool isIndexList = isFace && (prop.name == "vertex_indices" || prop.name == "vertex_index");
                corners.clear();
                for (int k = 0; k < static_cast<int>(n); ++k) {
                    if (!body.read(prop.type, value)) { truncated = true; break; }
                    if (isIndexList && value >= 0) corners.push_back(static_cast<std::uint32_t>(value));
                }
                if (isIndexList) {
                    for (std::size_t k = 2; k < corners.size(); ++k) {
                        mesh.indices.push_back(corners[0]);
                        mesh.indices.push_back(corners[k - 1]);
                        mesh.indices.push_back(corners[k]);
                    }
                }
            }

            if (isVertex && !truncated) {
                mesh.positions.insert(mesh.positions.end(), xyz, xyz + 3);
                if (hasColor) mesh.colors.insert(mesh.colors.end(), rgb, rgb + 3);
            }
        }
        if (truncated) break; // keep what we have; a cut-off file still gets a picture
    }

    if (mesh.indices.empty()) {
        error = mesh.positions.empty() ? "empty PLY file" : "PLY file is a point cloud (no faces)";
        return false;
    }
    return true;
}

} // namespace cadthumbs
