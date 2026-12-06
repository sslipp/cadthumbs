#include "thumbnail.h"

#include <algorithm>
#include <new>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cadthumbs {

namespace {

bool loadAndRender(Format format, Bytes data, int size, const CadThumbsSettings& settings, Image& image, std::string& error)
{
    Mesh mesh;
    if (!loadMesh(format, data, mesh, error)) return false;

    if (!renderThumbnail(mesh, std::clamp(size, 16, 2048), toRenderSettings(settings), image)) {
        error = "nothing to draw";
        return false;
    }
    return true;
}

#ifdef _WIN32
struct Call {
    Format format;
    Bytes data;
    int size;
    const CadThumbsSettings* settings;
    Image* image;
    std::string* error;
    bool ok = false;
};

DWORD WINAPI callEntry(void* parameter)
{
    Call& call = *static_cast<Call*>(parameter);
    try {
        call.ok = loadAndRender(call.format, call.data, call.size, *call.settings, *call.image, *call.error);
    } catch (const std::bad_alloc&) {
        *call.error = "out of memory";
    } catch (...) {
        *call.error = "unexpected error";
    }
    return 0;
}
#endif

} // namespace

RenderSettings toRenderSettings(const CadThumbsSettings& s)
{
    RenderSettings r;
    r.modelColor = s.modelColor & 0xffffff;
    r.useFileColors = s.useFileColors != 0;
    r.edges = s.edges != 0;
    r.view = s.view >= 0 && s.view < static_cast<int>(View::Count) ? static_cast<View>(s.view) : View::IsoRight;
    r.transparent = s.transparent != 0;
    r.background = s.background & 0xffffff;
    return r;
}

bool makeThumbnail(const wchar_t* name, Bytes data, int size, const CadThumbsSettings& settings, Image& image,
                   std::string& error)
{
    if (data.empty()) {
        error = "empty file";
        return false;
    }

    const Format format = detectFormat(name, data);
    if (format == Format::Unknown) {
        error = "unsupported file type";
        return false;
    }

    // Reading a big STEP assembly can take minutes. Explorer would sit there
    // with an empty frame the whole time, so past a (configurable) size we
    // leave the regular icon alone.
    if (isCadFormat(format) && settings.maxCadFileMb != 0 &&
        data.size() > static_cast<std::uint64_t>(settings.maxCadFileMb) * 1024 * 1024) {
        error = "file is larger than the configured limit";
        return false;
    }

#ifdef _WIN32
    // The CAD kernel recurses deeply on some models, and the threads of a
    // shell host only have the default 1 MB of stack. Do the work on a
    // thread of our own that has room to spare.
    if (isCadFormat(format)) {
        Call call { format, data, size, &settings, &image, &error };
        const HANDLE thread = CreateThread(nullptr, 64u << 20, callEntry, &call, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (thread) {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
            return call.ok;
        }
    }
#endif
    return loadAndRender(format, data, size, settings, image, error);
}

} // namespace cadthumbs
