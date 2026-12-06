// Asks the Windows shell for a thumbnail the way a folder view does, skipping
// the cache, and saves what comes back. Useful after registering the DLL to
// see whether Explorer really picks it up for a given file.
//
//   shell_thumb <file> <out.png> [size]

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <thumbcache.h>

#include "miniz.h"

#include <cstdio>
#include <vector>

// {50EF4544-AC9F-4A8E-B21B-8A26180DB13F}, not in every SDK's uuid library
static const CLSID kLocalThumbnailCache = { 0x50EF4544, 0xAC9F, 0x4A8E, { 0xB2, 0x1B, 0x8A, 0x26, 0x18, 0x0D, 0xB1, 0x3F } };

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3) {
        std::puts("usage: shell_thumb <file> <out.png> [size]");
        return 2;
    }
    const UINT size = argc > 3 ? static_cast<UINT>(_wtoi(argv[3])) : 256;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    wchar_t full[MAX_PATH];
    GetFullPathNameW(argv[1], MAX_PATH, full, nullptr);
    IShellItem* item = nullptr;
    HRESULT hr = SHCreateItemFromParsingName(full, nullptr, IID_PPV_ARGS(&item));
    if (FAILED(hr)) {
        std::printf("cannot open the file (0x%08lx)\n", static_cast<unsigned long>(hr));
        return 1;
    }

    IThumbnailCache* cache = nullptr;
    hr = CoCreateInstance(kLocalThumbnailCache, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&cache));
    if (FAILED(hr)) {
        std::printf("no thumbnail cache (0x%08lx)\n", static_cast<unsigned long>(hr));
        return 1;
    }

    ISharedBitmap* shared = nullptr;
    WTS_CACHEFLAGS flags = WTS_DEFAULT;
    hr = cache->GetThumbnail(item, size, static_cast<WTS_FLAGS>(WTS_FORCEEXTRACTION | WTS_EXTRACTDONOTCACHE), &shared, &flags, nullptr);
    if (FAILED(hr) || !shared) {
        std::printf("the shell has no thumbnail for this file (0x%08lx)\n", static_cast<unsigned long>(hr));
        return 1;
    }

    HBITMAP bitmap = nullptr;
    WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
    shared->GetSharedBitmap(&bitmap);
    shared->GetFormat(&alpha);
    BITMAP header {};
    if (!bitmap || GetObjectW(bitmap, sizeof header, &header) != sizeof header || header.bmBitsPixel != 32) {
        std::puts("unexpected bitmap format");
        return 1;
    }

    // GetDIBits hands the rows over top first whichever way the bitmap is stored
    const int width = header.bmWidth, height = header.bmHeight;
    BITMAPINFO info {};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4);
    const HDC screen = GetDC(nullptr);
    const int copied = GetDIBits(screen, bitmap, 0, static_cast<UINT>(height), pixels.data(), &info, DIB_RGB_COLORS);
    ReleaseDC(nullptr, screen);
    if (copied != height) {
        std::puts("cannot read the bitmap");
        return 1;
    }

    std::vector<unsigned char> rgba(pixels.size());
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        const unsigned char a = alpha == WTSAT_ARGB ? pixels[i + 3] : 255;
        for (int c = 0; c < 3; ++c) rgba[i + c] = a ? static_cast<unsigned char>(std::min(255, pixels[i + 2 - c] * 255 / a)) : 0;
        rgba[i + 3] = a;
    }

    std::size_t length = 0;
    void* png = tdefl_write_image_to_png_file_in_memory_ex(rgba.data(), width, height, 4, &length, 6, MZ_FALSE);
    const HANDLE file = CreateFileW(argv[2], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    if (!png || file == INVALID_HANDLE_VALUE || !WriteFile(file, png, static_cast<DWORD>(length), &written, nullptr)) {
        std::puts("cannot write the PNG file");
        return 1;
    }
    CloseHandle(file);
    mz_free(png);

    std::printf("%dx%d, alpha type %d, %s\n", width, height, static_cast<int>(alpha),
                (flags & WTS_CACHED) ? "from the cache" : "extracted by a handler");
    shared->Release();
    cache->Release();
    item->Release();
    CoUninitialize();
    return 0;
}
