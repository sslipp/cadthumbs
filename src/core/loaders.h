#pragma once

#include "mesh.h"

#include <cstdint>
#include <span>
#include <string>

namespace cadthumbs {

enum class Format {
    Unknown = -1,
    Stl,
    Step,
    Iges,
    Brep,
    Obj,
    ThreeMf,
    Ply,
    Count
};

struct FormatInfo {
    Format format;
    const wchar_t* label;
    const wchar_t* extensions[3]; // with the leading dot, null terminated list
};

// One entry per Format value, in enum order.
extern const FormatInfo kFormats[static_cast<int>(Format::Count)];

inline std::uint32_t formatBit(Format f) { return 1u << static_cast<int>(f); }
constexpr std::uint32_t kAllFormats = (1u << static_cast<int>(Format::Count)) - 1;

// True for the formats that need the CAD kernel (STEP, IGES, BREP).
inline bool isCadFormat(Format f) { return f == Format::Step || f == Format::Iges || f == Format::Brep; }

// Works out the format from the file name and, failing that, from the first
// bytes of the content. `name` may be null or empty.
Format detectFormat(const wchar_t* name, std::span<const std::uint8_t> data);

using Bytes = std::span<const std::uint8_t>;

// Every loader fills `mesh` and returns true, or returns false with a short
// reason in `error`. They never throw.
bool loadStl(Bytes data, Mesh& mesh, std::string& error);
bool loadObj(Bytes data, Mesh& mesh, std::string& error);
bool loadPly(Bytes data, Mesh& mesh, std::string& error);
bool load3mf(Bytes data, Mesh& mesh, std::string& error);
// B-rep formats; `relativeDeflection` is the chord error as a fraction of the
// model's bounding box diagonal.
bool loadCad(Format format, Bytes data, Mesh& mesh, std::string& error, double relativeDeflection = 0.0015);

// Whether this build was linked against OpenCascade.
bool cadSupportAvailable();

bool loadMesh(Format format, Bytes data, Mesh& mesh, std::string& error);

} // namespace cadthumbs
