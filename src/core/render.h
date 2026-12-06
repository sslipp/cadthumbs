#pragma once

#include "mesh.h"

#include <cstdint>
#include <vector>

namespace cadthumbs {

enum class View { IsoRight, IsoLeft, Front, Top, Right, Count };

struct RenderSettings {
    std::uint32_t modelColor = 0x8CA0B6; // 0xRRGGBB, used when the file has no colours
    bool useFileColors = true;
    bool edges = true;
    View view = View::IsoRight;
    bool transparent = true;
    std::uint32_t background = 0xFFFFFF; // only when !transparent
};

struct Image {
    int size = 0;                   // square, `size` x `size`
    std::vector<std::uint8_t> bgra; // premultiplied alpha, top row first
};

// Software-renders `mesh` into a square image. No GPU, no window, no global
// state: safe to call from any thread of any process. Returns false if the
// mesh is empty or degenerate.
bool renderThumbnail(const Mesh& mesh, int size, const RenderSettings& settings, Image& out);

} // namespace cadthumbs
