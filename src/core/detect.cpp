#include "loaders.h"
#include "text.h"

#include <cwchar>
#include <exception>
#include <string_view>

namespace cadthumbs {

const FormatInfo kFormats[static_cast<int>(Format::Count)] = {
    { Format::Stl, L"STL", { L".stl", nullptr, nullptr } },
    { Format::Step, L"STEP", { L".step", L".stp", nullptr } },
    { Format::Iges, L"IGES", { L".iges", L".igs", nullptr } },
    { Format::Brep, L"BREP", { L".brep", L".brp", nullptr } },
    { Format::Obj, L"OBJ", { L".obj", nullptr, nullptr } },
    { Format::ThreeMf, L"3MF", { L".3mf", nullptr, nullptr } },
    { Format::Ply, L"PLY", { L".ply", nullptr, nullptr } },
};

namespace {

bool endsWithNoCase(std::wstring_view name, std::wstring_view suffix)
{
    if (name.size() < suffix.size()) return false;
    name.remove_prefix(name.size() - suffix.size());
    for (std::size_t i = 0; i < suffix.size(); ++i) {
        wchar_t c = name[i];
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + 32); // extensions are ASCII
        if (c != suffix[i]) return false;
    }
    return true;
}

Format sniff(Bytes data)
{
    const std::size_t n = data.size() < 512 ? data.size() : 512;
    const std::string_view head(reinterpret_cast<const char*>(data.data()), n);

    if (head.starts_with("PK\x03\x04")) return Format::ThreeMf;
    if (head.starts_with("ply")) return Format::Ply;
    if (head.find("ISO-10303-21") != std::string_view::npos) return Format::Step;
    if (head.starts_with("DBRep_DrawableShape") || head.starts_with("CASCADE Topology")) return Format::Brep;
    // IGES is fixed-width: 80 columns, section letter in column 73
    if (head.size() >= 82 && head[72] == 'S' && (head[80] == '\n' || head[80] == '\r')) return Format::Iges;
    if (head.find("facet") != std::string_view::npos || data.size() >= 84) return Format::Stl;
    return Format::Unknown;
}

} // namespace

Format detectFormat(const wchar_t* name, Bytes data)
{
    if (name && *name) {
        const std::wstring_view view(name);
        for (const FormatInfo& info : kFormats)
            for (const wchar_t* ext : info.extensions)
                if (ext && endsWithNoCase(view, ext)) return info.format;
    }
    return sniff(data);
}

bool loadMesh(Format format, Bytes data, Mesh& mesh, std::string& error)
{
    try {
        bool ok = false;
        switch (format) {
        case Format::Stl: ok = loadStl(data, mesh, error); break;
        case Format::Obj: ok = loadObj(data, mesh, error); break;
        case Format::Ply: ok = loadPly(data, mesh, error); break;
        case Format::ThreeMf: ok = load3mf(data, mesh, error); break;
        case Format::Step:
        case Format::Iges:
        case Format::Brep: ok = loadCad(format, data, mesh, error); break;
        default: error = "unsupported file type"; break;
        }
        if (!ok) return false;
        if (!sanitize(mesh)) {
            error = "no drawable geometry";
            return false;
        }
        computeSmoothNormals(mesh);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
    } catch (...) {
        error = "unexpected error while reading the file";
    }
    return false;
}

} // namespace cadthumbs
