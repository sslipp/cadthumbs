// Development helper: renders a model file to a PNG using the core library
// directly, without COM or the DLL. Handy for checking loader and renderer
// changes.
//
//   render_cli <model> <out.png> [size] [view 0-4] [rrggbb]

#include "thumbnail.h"

#include "miniz.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: render_cli <model> <out.png> [size] [view] [rrggbb]\n");
        return 2;
    }

    std::ifstream file(argv[1], std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    const std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    CadThumbsSettings settings {};
    settings.modelColor = argc > 5 ? static_cast<std::uint32_t>(std::strtoul(argv[5], nullptr, 16)) : 0x8CA0B6;
    settings.useFileColors = 1;
    settings.edges = 1;
    settings.view = argc > 4 ? std::atoi(argv[4]) : 0;
    settings.transparent = 1;
    settings.background = 0xffffff;
    const int size = argc > 3 ? std::atoi(argv[3]) : 256;

    const std::string narrow(argv[1]);
    const std::wstring name(narrow.begin(), narrow.end());

    cadthumbs::Image image;
    std::string error;
    const auto start = std::chrono::steady_clock::now();
    const bool ok = cadthumbs::makeThumbnail(name.c_str(), data, size, settings, image, error);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    if (!ok) {
        std::fprintf(stderr, "failed after %lld ms: %s\n", static_cast<long long>(ms), error.c_str());
        return 1;
    }

    // premultiplied BGRA -> straight RGBA for the PNG
    std::vector<std::uint8_t> rgba(image.bgra.size());
    for (std::size_t i = 0; i < image.bgra.size(); i += 4) {
        const std::uint8_t a = image.bgra[i + 3];
        for (int c = 0; c < 3; ++c)
            rgba[i + c] = a ? static_cast<std::uint8_t>(image.bgra[i + 2 - c] * 255 / a) : 0;
        rgba[i + 3] = a;
    }
    std::size_t pngSize = 0;
    void* png = tdefl_write_image_to_png_file_in_memory_ex(rgba.data(), image.size, image.size, 4, &pngSize, 6, MZ_FALSE);
    if (!png) return 1;
    std::ofstream(argv[2], std::ios::binary).write(static_cast<const char*>(png), static_cast<std::streamsize>(pngSize));
    mz_free(png);

    std::printf("%s: %dx%d in %lld ms\n", argv[1], image.size, image.size, static_cast<long long>(ms));
    return 0;
}
