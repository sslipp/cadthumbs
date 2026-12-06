#include "common.h"

#include "thumbnail.h"

#include <objbase.h>
#include <propsys.h>
#include <shlwapi.h>
#include <thumbcache.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>
#include <vector>

// The COM side: Explorer creates a Provider per file, hands it the file as a
// stream and asks for a bitmap of a given size.

namespace cadthumbs {

namespace {

std::atomic<long> g_objects { 0 };
std::atomic<long> g_locks { 0 };

// Anything bigger is not going to be read into memory inside a shell host.
constexpr ULONGLONG kMaxFileSize = 1536ull * 1024 * 1024;

bool readAll(IStream* stream, ULONGLONG size, std::vector<std::uint8_t>& data)
{
    LARGE_INTEGER zero {};
    if (FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr))) return false;

    data.resize(static_cast<std::size_t>(size));
    std::size_t done = 0;
    while (done < data.size()) {
        const std::size_t want = std::min<std::size_t>(data.size() - done, 8u << 20);
        ULONG got = 0;
        const HRESULT hr = stream->Read(data.data() + done, static_cast<ULONG>(want), &got);
        if (FAILED(hr) || got == 0) break;
        done += got;
    }
    data.resize(done);
    return done > 0;
}

HBITMAP toBitmap(const Image& image)
{
    BITMAPINFO info {};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = image.size;
    info.bmiHeader.biHeight = -image.size; // top-down, like our buffer
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap && bits) std::memcpy(bits, image.bgra.data(), image.bgra.size());
    return bitmap;
}

class Provider final : public IInitializeWithStream, public IThumbnailProvider {
public:
    Provider() { ++g_objects; }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** out) override
    {
        if (!out) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IInitializeWithStream))
            *out = static_cast<IInitializeWithStream*>(this);
        else if (riid == __uuidof(IThumbnailProvider))
            *out = static_cast<IThumbnailProvider*>(this);
        else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++refs_); }
    IFACEMETHODIMP_(ULONG) Release() override
    {
        const long left = --refs_;
        if (left == 0) delete this;
        return static_cast<ULONG>(left);
    }

    // IInitializeWithStream
    IFACEMETHODIMP Initialize(IStream* stream, DWORD) override
    {
        if (!stream) return E_INVALIDARG;
        if (stream_) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        stream_ = stream;
        stream_->AddRef();
        return S_OK;
    }

    // IThumbnailProvider
    IFACEMETHODIMP GetThumbnail(UINT cx, HBITMAP* bitmap, WTS_ALPHATYPE* alpha) override
    {
        if (!bitmap || !alpha) return E_POINTER;
        *bitmap = nullptr;
        *alpha = WTSAT_UNKNOWN;
        if (!stream_) return E_UNEXPECTED;

        // Nothing may escape into Explorer's host process: returning a
        // failure just means the file keeps its ordinary icon.
        try {
            STATSTG stat {};
            if (FAILED(stream_->Stat(&stat, STATFLAG_DEFAULT))) return E_FAIL;
            const std::wstring name = stat.pwcsName ? stat.pwcsName : L"";
            if (stat.pwcsName) CoTaskMemFree(stat.pwcsName);

            const ULONGLONG size = stat.cbSize.QuadPart;
            if (size == 0 || size > kMaxFileSize) return E_FAIL;

            std::vector<std::uint8_t> data;
            if (!readAll(stream_, size, data)) return E_FAIL;

            CadThumbsSettings settings;
            CadThumbsLoadSettings(&settings);

            Image image;
            std::string error;
            if (!makeThumbnail(name.c_str(), data, static_cast<int>(cx), settings, image, error)) return E_FAIL;

            *bitmap = toBitmap(image);
            if (!*bitmap) return E_OUTOFMEMORY;
            *alpha = settings.transparent ? WTSAT_ARGB : WTSAT_RGB;
            return S_OK;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (...) {
            return E_FAIL;
        }
    }

private:
    ~Provider()
    {
        if (stream_) stream_->Release();
        --g_objects;
    }

    std::atomic<long> refs_ { 1 };
    IStream* stream_ = nullptr;
};

class Factory final : public IClassFactory {
public:
    IFACEMETHODIMP QueryInterface(REFIID riid, void** out) override
    {
        if (!out) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *out = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    // lives in static storage, so reference counting has nothing to free
    IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }

    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** out) override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        Provider* provider = new (std::nothrow) Provider();
        if (!provider) return E_OUTOFMEMORY;
        const HRESULT hr = provider->QueryInterface(riid, out);
        provider->Release();
        return hr;
    }
    IFACEMETHODIMP LockServer(BOOL lock) override
    {
        if (lock) ++g_locks;
        else --g_locks;
        return S_OK;
    }
};

Factory g_factory;

} // namespace

} // namespace cadthumbs

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    if (clsid != cadthumbs::kClsid) return CLASS_E_CLASSNOTAVAILABLE;
    return cadthumbs::g_factory.QueryInterface(riid, out);
}

extern "C" HRESULT WINAPI DllCanUnloadNow()
{
    return cadthumbs::g_objects == 0 && cadthumbs::g_locks == 0 ? S_OK : S_FALSE;
}
