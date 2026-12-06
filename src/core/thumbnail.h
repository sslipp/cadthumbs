#pragma once

#include "loaders.h"
#include "render.h"

#include "cadthumbs.h"

#include <string>

namespace cadthumbs {

RenderSettings toRenderSettings(const CadThumbsSettings& settings);

// The whole pipeline: detect the format, read the mesh, draw it.
// `name` is the file name if known (used for the extension), may be null.
bool makeThumbnail(const wchar_t* name, Bytes data, int size, const CadThumbsSettings& settings, Image& image,
                   std::string& error);

} // namespace cadthumbs
