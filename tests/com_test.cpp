// Loads cadthumbs.dll by path and drives it through the same COM interfaces
// Explorer uses. Nothing is registered and nothing is read from the registry
// apart from the saved settings.
//
//   com_test <cadthumbs.dll> [model file]

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <objbase.h>
#include <propsys.h>
#include <shlwapi.h>
#include <thumbcache.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

const CLSID kClsid = { 0xF54BF277, 0x362D, 0x413B, { 0xAC, 0xA0, 0x67, 0xF6, 0xF7, 0xC1, 0xD8, 0x06 } };

int fail(const char* what, HRESULT hr = S_OK)
{
    std::printf("FAILED: %s (0x%08lx)\n", what, static_cast<unsigned long>(hr));
    return 1;
}

std::vector<unsigned char> tetrahedronStl()
{
    const float t[4][9] = { { 0, 0, 0, 0, 10, 0, 10, 0, 0 }, { 0, 0, 0, 10, 0, 0, 0, 0, 10 },
                            { 10, 0, 0, 0, 10, 0, 0, 0, 10 }, { 0, 0, 0, 0, 0, 10, 0, 10, 0 } };
    std::vector<unsigned char> out(84 + 4 * 50, 0);
    out[80] = 4;
    for (int i = 0; i < 4; ++i) std::memcpy(out.data() + 84 + i * 50 + 12, t[i], 36);
    return out;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) return fail("usage: com_test <cadthumbs.dll> [model]");

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll) return fail("LoadLibrary", HRESULT_FROM_WIN32(GetLastError()));

    using GetClassObject = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
    using CanUnloadNow = HRESULT(WINAPI*)();
    const auto getClassObject = reinterpret_cast<GetClassObject>(reinterpret_cast<void*>(GetProcAddress(dll, "DllGetClassObject")));
    const auto canUnloadNow = reinterpret_cast<CanUnloadNow>(reinterpret_cast<void*>(GetProcAddress(dll, "DllCanUnloadNow")));
    if (!getClassObject || !canUnloadNow) return fail("exports missing");

    IClassFactory* factory = nullptr;
    HRESULT hr = getClassObject(kClsid, IID_IClassFactory, reinterpret_cast<void**>(&factory));
    if (FAILED(hr)) return fail("DllGetClassObject", hr);

    IStream* stream = nullptr;
    if (argc > 2) {
        hr = SHCreateStreamOnFileEx(argv[2], STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream);
        if (FAILED(hr)) return fail("open model", hr);
    } else {
        const std::vector<unsigned char> stl = tetrahedronStl();
        stream = SHCreateMemStream(stl.data(), static_cast<UINT>(stl.size()));
        if (!stream) return fail("SHCreateMemStream");
    }

    IInitializeWithStream* init = nullptr;
    hr = factory->CreateInstance(nullptr, __uuidof(IInitializeWithStream), reinterpret_cast<void**>(&init));
    if (FAILED(hr)) return fail("CreateInstance", hr);
    hr = init->Initialize(stream, STGM_READ);
    if (FAILED(hr)) return fail("Initialize", hr);
    if (init->Initialize(stream, STGM_READ) != HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED)) return fail("second Initialize must be refused");

    IThumbnailProvider* provider = nullptr;
    hr = init->QueryInterface(__uuidof(IThumbnailProvider), reinterpret_cast<void**>(&provider));
    if (FAILED(hr)) return fail("QueryInterface(IThumbnailProvider)", hr);

    HBITMAP bitmap = nullptr;
    WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
    hr = provider->GetThumbnail(256, &bitmap, &alpha);
    if (FAILED(hr) || !bitmap) return fail("GetThumbnail", hr);

    DIBSECTION section {};
    if (GetObjectW(bitmap, sizeof section, &section) != sizeof section) return fail("not a DIB section");
    if (section.dsBm.bmWidth != 256 || section.dsBm.bmBitsPixel != 32) return fail("unexpected bitmap format");
    std::size_t painted = 0;
    const auto* pixels = static_cast<const unsigned char*>(section.dsBm.bmBits);
    for (std::size_t i = 0; i < 256u * 256u; ++i) painted += pixels[i * 4 + 3] != 0;
    if (painted < 2000) return fail("the bitmap is empty");
    std::printf("thumbnail %ldx%ld, alpha type %d, %zu pixels painted\n", section.dsBm.bmWidth, section.dsBm.bmHeight,
                static_cast<int>(alpha), painted);
    DeleteObject(bitmap);

    if (canUnloadNow() != S_FALSE) return fail("DllCanUnloadNow should refuse while an object is alive");
    provider->Release();
    init->Release();
    stream->Release();
    factory->Release();
    if (canUnloadNow() != S_OK) return fail("DllCanUnloadNow should agree once everything is released");

    // an unknown class id must be turned down
    IUnknown* other = nullptr;
    if (getClassObject(IID_IClassFactory, IID_IUnknown, reinterpret_cast<void**>(&other)) != CLASS_E_CLASSNOTAVAILABLE)
        return fail("foreign CLSID accepted");

    FreeLibrary(dll);
    CoUninitialize();
    std::puts("ok");
    return 0;
}
