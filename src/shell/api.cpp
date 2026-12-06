#include "common.h"

#include "thumbnail.h"
#include "version.h"

#include "miniz.h"

#include <emptyvc.h>
#include <objbase.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace cadthumbs {

HINSTANCE g_module = nullptr;

std::wstring modulePath()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(g_module, path.data(), static_cast<DWORD>(path.size()));
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

std::wstring widen(const std::string& utf8)
{
    if (utf8.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), length);
    return wide;
}

namespace {

// Read-only view of a whole file. Mapping instead of reading keeps a
// multi-hundred-megabyte STL from being copied just to be parsed.
class MappedFile {
public:
    explicit MappedFile(const wchar_t* path)
    {
        file_ = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER size {};
        if (!GetFileSizeEx(file_, &size) || size.QuadPart == 0) return;
        mapping_ = CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!mapping_) return;
        view_ = MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0);
        if (view_) size_ = static_cast<std::size_t>(size.QuadPart);
    }
    ~MappedFile()
    {
        if (view_) UnmapViewOfFile(view_);
        if (mapping_) CloseHandle(mapping_);
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    }
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    bool ok() const { return view_ != nullptr; }
    Bytes bytes() const { return { static_cast<const std::uint8_t*>(view_), size_ }; }

private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
    HANDLE mapping_ = nullptr;
    void* view_ = nullptr;
    std::size_t size_ = 0;
};

void setError(wchar_t* out, int chars, const std::wstring& message)
{
    if (out && chars > 0) lstrcpynW(out, message.c_str(), chars);
}

bool renderBytes(const wchar_t* name, Bytes data, int size, const CadThumbsSettings* settings, Image& image,
                 std::wstring& error)
{
    CadThumbsSettings local;
    if (settings) local = *settings;
    else CadThumbsLoadSettings(&local);

    try {
        std::string reason;
        if (!makeThumbnail(name, data, size, local, image, reason)) {
            error = widen(reason);
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        error = widen(e.what());
    } catch (...) {
        error = L"unexpected error";
    }
    return false;
}

bool renderFile(const wchar_t* path, int size, const CadThumbsSettings* settings, Image& image, std::wstring& error)
{
    if (!path || size <= 0) {
        error = L"invalid arguments";
        return false;
    }
    try {
        MappedFile file(path);
        if (!file.ok()) {
            error = L"cannot open the file";
            return false;
        }
        return renderBytes(path, file.bytes(), size, settings, image, error);
    } catch (const std::exception& e) {
        error = widen(e.what());
    } catch (...) {
        error = L"unexpected error";
    }
    return false;
}

DWORD readDword(HKEY key, const wchar_t* name, DWORD fallback)
{
    DWORD value = 0, bytes = sizeof value;
    return RegGetValueW(key, nullptr, name, RRF_RT_REG_DWORD, nullptr, &value, &bytes) == ERROR_SUCCESS ? value : fallback;
}

} // namespace

} // namespace cadthumbs

using namespace cadthumbs;

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

extern "C" const wchar_t* CadThumbsVersion(void) { return CADTHUMBS_VERSION_WSTRING; }

extern "C" int CadThumbsHasCadSupport(void) { return cadSupportAvailable() ? 1 : 0; }

extern "C" void CadThumbsDefaultSettings(CadThumbsSettings* s)
{
    if (!s) return;
    s->modelColor = 0x8CA0B6;
    s->useFileColors = 1;
    s->edges = 1;
    s->view = CADTHUMBS_VIEW_ISO_RIGHT;
    s->transparent = 1;
    s->background = 0xFFFFFF;
    s->maxCadFileMb = 100;
    s->hideBadge = 1;
}

// Settings are always per user (HKCU), also for a machine-wide install: how
// thumbnails look is a matter of taste, not of administration.
extern "C" void CadThumbsLoadSettings(CadThumbsSettings* s)
{
    if (!s) return;
    CadThumbsDefaultSettings(s);
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return;
    s->modelColor = readDword(key, L"ModelColor", s->modelColor) & 0xffffff;
    s->useFileColors = static_cast<int32_t>(readDword(key, L"UseFileColors", 1)) != 0;
    s->edges = static_cast<int32_t>(readDword(key, L"Edges", 1)) != 0;
    s->view = static_cast<int32_t>(std::min<DWORD>(readDword(key, L"View", 0), CADTHUMBS_VIEW_RIGHT));
    s->transparent = static_cast<int32_t>(readDword(key, L"Transparent", 1)) != 0;
    s->background = readDword(key, L"Background", s->background) & 0xffffff;
    s->maxCadFileMb = readDword(key, L"MaxCadFileMb", s->maxCadFileMb);
    s->hideBadge = static_cast<int32_t>(readDword(key, L"HideBadge", 1)) != 0;
    RegCloseKey(key);
}

extern "C" int CadThumbsSaveSettings(const CadThumbsSettings* s)
{
    if (!s) return 0;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return 0;
    const auto put = [key](const wchar_t* name, DWORD value) {
        return RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof value) == ERROR_SUCCESS;
    };
    bool ok = put(L"ModelColor", s->modelColor & 0xffffff);
    ok = put(L"UseFileColors", s->useFileColors != 0) && ok;
    ok = put(L"Edges", s->edges != 0) && ok;
    ok = put(L"View", static_cast<DWORD>(s->view)) && ok;
    ok = put(L"Transparent", s->transparent != 0) && ok;
    ok = put(L"Background", s->background & 0xffffff) && ok;
    ok = put(L"MaxCadFileMb", s->maxCadFileMb) && ok;
    ok = put(L"HideBadge", s->hideBadge != 0) && ok;
    RegCloseKey(key);
    return ok ? 1 : 0;
}

extern "C" int CadThumbsRenderFile(const wchar_t* path, int size, const CadThumbsSettings* settings, uint8_t* bgra,
                                   wchar_t* error, int errorChars)
{
    if (!bgra) return 0;
    Image image;
    std::wstring reason;
    if (!renderFile(path, size, settings, image, reason)) {
        setError(error, errorChars, reason);
        return 0;
    }
    std::memcpy(bgra, image.bgra.data(), image.bgra.size());
    return 1;
}

extern "C" int CadThumbsRenderMemory(const void* data, size_t bytes, const wchar_t* name, int size,
                                     const CadThumbsSettings* settings, uint8_t* bgra, wchar_t* error, int errorChars)
{
    if (!data || !bgra || size <= 0) return 0;
    Image image;
    std::wstring reason;
    if (!renderBytes(name, Bytes(static_cast<const std::uint8_t*>(data), bytes), size, settings, image, reason)) {
        setError(error, errorChars, reason);
        return 0;
    }
    std::memcpy(bgra, image.bgra.data(), image.bgra.size());
    return 1;
}

extern "C" int CadThumbsRenderToPng(const wchar_t* path, const wchar_t* pngPath, int size,
                                    const CadThumbsSettings* settings, wchar_t* error, int errorChars)
{
    Image image;
    std::wstring reason;
    if (!pngPath || !renderFile(path, size, settings, image, reason)) {
        setError(error, errorChars, reason.empty() ? L"invalid arguments" : reason);
        return 0;
    }

    // PNG wants straight alpha in RGBA order
    std::vector<std::uint8_t> rgba(image.bgra.size());
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        const std::uint8_t a = image.bgra[i + 3];
        for (int c = 0; c < 3; ++c)
            rgba[i + c] = a ? static_cast<std::uint8_t>(std::min(255, image.bgra[i + 2 - c] * 255 / a)) : 0;
        rgba[i + 3] = a;
    }

    std::size_t length = 0;
    void* png = tdefl_write_image_to_png_file_in_memory_ex(rgba.data(), image.size, image.size, 4, &length, 6, MZ_FALSE);
    if (!png) {
        setError(error, errorChars, L"out of memory");
        return 0;
    }
    const HANDLE file = CreateFileW(pngPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    const bool ok = file != INVALID_HANDLE_VALUE && WriteFile(file, png, static_cast<DWORD>(length), &written, nullptr) &&
                    written == length;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    mz_free(png);
    if (!ok) setError(error, errorChars, L"cannot write the PNG file");
    return ok ? 1 : 0;
}

// Explorer keeps its thumbnail database open, so the files cannot simply be
// deleted. The shell's own disk-cleanup handler knows how to empty it.
extern "C" int CadThumbsClearThumbnailCache(void)
{
    static const CLSID kThumbnailCleaner = { 0x889900c3, 0x59f3, 0x4c2f, { 0xae, 0x21, 0xa4, 0x09, 0xea, 0x01, 0xe6, 0x05 } };
    constexpr wchar_t kCleanerKey[] =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VolumeCaches\\Thumbnail Cache";

    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    IEmptyVolumeCache* cleaner = nullptr;
    if (SUCCEEDED(CoCreateInstance(kThumbnailCleaner, nullptr, CLSCTX_INPROC_SERVER, IID_IEmptyVolumeCache,
                                   reinterpret_cast<void**>(&cleaner)))) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kCleanerKey, 0, KEY_READ, &key) == ERROR_SUCCESS) {
            wchar_t windows[MAX_PATH] = L"C:\\";
            GetWindowsDirectoryW(windows, MAX_PATH);
            windows[3] = L'\0'; // just the drive, "C:\"

            LPWSTR name = nullptr, description = nullptr;
            DWORD flags = 0;
            if (SUCCEEDED(cleaner->Initialize(key, windows, &name, &description, &flags))) {
                DWORDLONG used = 0;
                cleaner->GetSpaceUsed(&used, nullptr);
                ok = SUCCEEDED(cleaner->Purge(static_cast<DWORDLONG>(-1), nullptr));
                cleaner->Deactivate(&flags);
            }
            if (name) CoTaskMemFree(name);
            if (description) CoTaskMemFree(description);
            RegCloseKey(key);
        }
        cleaner->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return ok ? 1 : 0;
}
