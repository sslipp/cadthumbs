#include "common.h"

#include "cadthumbs.h"
#include "loaders.h"

#include <olectl.h>
#include <shlobj.h>

#include <string>
#include <vector>

// Shell registration, per user (HKCU) or per machine (HKLM).
//
//   Software\Classes\CLSID\{ours}\InprocServer32          -> path of this DLL
//   Software\Classes\<.ext>\ShellEx\{E357FCCD-...}        -> {ours}
//   Software\Classes\SystemFileAssociations\<.ext>\ShellEx\{E357FCCD-...}
//
// {E357FCCD-A995-4576-B01F-234630154E96} is the shell's well-known id for
// "thumbnail handler". Both extension locations are written because which
// one Explorer consults depends on whether some application has claimed the
// file type.

namespace cadthumbs {

namespace {

constexpr wchar_t kHandlerKind[] = L"{E357FCCD-A995-4576-B01F-234630154E96}";
constexpr wchar_t kClasses[] = L"Software\\Classes\\";
constexpr wchar_t kApproved[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved";

HKEY rootKey(bool machine) { return machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER; }

bool readString(HKEY root, const std::wstring& key, const wchar_t* value, std::wstring& out)
{
    wchar_t buffer[1024];
    DWORD bytes = sizeof buffer;
    if (RegGetValueW(root, key.c_str(), value, RRF_RT_REG_SZ, nullptr, buffer, &bytes) != ERROR_SUCCESS) return false;
    out = buffer;
    return true;
}

bool writeString(HKEY root, const std::wstring& key, const wchar_t* value, const std::wstring& data)
{
    HKEY handle = nullptr;
    if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) != ERROR_SUCCESS)
        return false;
    const LSTATUS status = RegSetValueExW(handle, value, 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()),
                                          static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(handle);
    return status == ERROR_SUCCESS;
}

void deleteValue(HKEY root, const std::wstring& key, const wchar_t* value)
{
    HKEY handle = nullptr;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_SET_VALUE, &handle) != ERROR_SUCCESS) return;
    RegDeleteValueW(handle, value);
    RegCloseKey(handle);
}

// Removes a key only if nothing is left in it, so we never take somebody
// else's values or subkeys with us.
void deleteKeyIfEmpty(HKEY root, const std::wstring& key)
{
    HKEY handle = nullptr;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ, &handle) != ERROR_SUCCESS) return;
    DWORD subkeys = 0, values = 0;
    RegQueryInfoKeyW(handle, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(handle);
    if (subkeys == 0 && values == 0) RegDeleteKeyW(root, key.c_str());
}

std::wstring classKey() { return std::wstring(kClasses) + L"CLSID\\" + kClsidString; }

// The two places a thumbnail handler can be attached to an extension.
std::vector<std::wstring> handlerParents(const wchar_t* extension)
{
    return {
        std::wstring(kClasses) + extension,
        std::wstring(kClasses) + L"SystemFileAssociations\\" + extension,
    };
}

// Where the handler we displaced is remembered, so uninstalling puts it back.
std::wstring previousKey() { return std::wstring(kSettingsKey) + L"\\Previous"; }

// Explorer stamps the icon of the associated program into the corner of a
// thumbnail unless the file type says otherwise with an empty TypeOverlay.
// We only ever add the value, and remember that we did, so a TypeOverlay
// somebody else has set is never changed or removed.
constexpr wchar_t kOverlay[] = L"TypeOverlay";

std::wstring overlayMarker(const std::wstring& parent) { return L"overlay:" + parent; }

void setBadgeHidden(HKEY root, const std::wstring& parent, bool hidden)
{
    std::wstring marker;
    const bool ours = readString(root, previousKey(), overlayMarker(parent).c_str(), marker);
    if (hidden) {
        std::wstring existing;
        if (ours || readString(root, parent, kOverlay, existing)) return;
        if (writeString(root, parent, kOverlay, L"")) writeString(root, previousKey(), overlayMarker(parent).c_str(), L"1");
    } else if (ours) {
        deleteValue(root, parent, kOverlay);
        deleteValue(root, previousKey(), overlayMarker(parent).c_str());
    }
}

bool attach(bool machine, const wchar_t* extension, bool hideBadge)
{
    const HKEY root = rootKey(machine);
    bool ok = true;
    for (const std::wstring& parent : handlerParents(extension)) {
        setBadgeHidden(root, parent, hideBadge);
        const std::wstring key = parent + L"\\ShellEx\\" + kHandlerKind;
        std::wstring current;
        if (readString(root, key, nullptr, current) && _wcsicmp(current.c_str(), kClsidString) != 0 && !current.empty())
            writeString(root, previousKey(), parent.c_str(), current);
        ok = writeString(root, key, nullptr, kClsidString) && ok;
    }
    return ok;
}

void detach(bool machine, const wchar_t* extension)
{
    const HKEY root = rootKey(machine);
    for (const std::wstring& parent : handlerParents(extension)) {
        const std::wstring shellEx = parent + L"\\ShellEx";
        const std::wstring key = shellEx + L"\\" + kHandlerKind;
        setBadgeHidden(root, parent, false);

        std::wstring current;
        if (!readString(root, key, nullptr, current) || _wcsicmp(current.c_str(), kClsidString) != 0) {
            deleteKeyIfEmpty(root, parent);
            continue; // not ours (any more), leave it alone
        }

        std::wstring previous;
        if (readString(root, previousKey(), parent.c_str(), previous)) {
            writeString(root, key, nullptr, previous);
            deleteValue(root, previousKey(), parent.c_str());
        } else {
            RegDeleteKeyW(root, key.c_str());
            deleteKeyIfEmpty(root, shellEx);
            deleteKeyIfEmpty(root, parent);
        }
    }
}

bool attached(bool machine, const wchar_t* extension)
{
    std::wstring current;
    const std::wstring key = handlerParents(extension)[0] + L"\\ShellEx\\" + kHandlerKind;
    return readString(rootKey(machine), key, nullptr, current) && _wcsicmp(current.c_str(), kClsidString) == 0;
}

bool registeredPath(bool machine, std::wstring& path)
{
    return readString(rootKey(machine), classKey() + L"\\InprocServer32", nullptr, path);
}

void notifyShell() { SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr); }

} // namespace

} // namespace cadthumbs

using namespace cadthumbs;

extern "C" int CadThumbsRegister(int machine, uint32_t formats)
{
    const bool m = machine != 0;
    const HKEY root = rootKey(m);
    const std::wstring path = modulePath();

    // a build without OpenCascade must not claim files it cannot draw
    if (!cadSupportAvailable())
        formats &= ~(formatBit(Format::Step) | formatBit(Format::Iges) | formatBit(Format::Brep));

    CadThumbsSettings settings;
    CadThumbsLoadSettings(&settings);

    bool ok = true;
    if (formats & kAllFormats) {
        ok = writeString(root, classKey(), nullptr, L"CadThumbs thumbnail provider") && ok;
        ok = writeString(root, classKey() + L"\\InprocServer32", nullptr, path) && ok;
        ok = writeString(root, classKey() + L"\\InprocServer32", L"ThreadingModel", L"Apartment") && ok;
        if (m) writeString(root, kApproved, kClsidString, L"CadThumbs thumbnail provider");
    }
    if (!ok) return 0;

    for (const FormatInfo& info : kFormats) {
        const bool wanted = (formats & formatBit(info.format)) != 0;
        for (const wchar_t* extension : info.extensions) {
            if (!extension) continue;
            if (wanted) ok = attach(m, extension, settings.hideBadge != 0) && ok;
            else detach(m, extension);
        }
    }

    if (!(formats & kAllFormats)) return CadThumbsUnregister(machine);

    notifyShell();
    return ok ? 1 : 0;
}

extern "C" int CadThumbsUnregister(int machine)
{
    const bool m = machine != 0;
    const HKEY root = rootKey(m);

    for (const FormatInfo& info : kFormats)
        for (const wchar_t* extension : info.extensions)
            if (extension) detach(m, extension);

    RegDeleteTreeW(root, classKey().c_str());
    RegDeleteKeyW(root, classKey().c_str());
    if (m) deleteValue(root, kApproved, kClsidString);
    deleteKeyIfEmpty(root, previousKey());
    deleteKeyIfEmpty(root, kSettingsKey);

    notifyShell();
    return 1;
}

extern "C" uint32_t CadThumbsRegisteredFormats(int machine)
{
    const bool m = machine != 0;
    std::wstring path;
    if (!registeredPath(m, path) || _wcsicmp(path.c_str(), modulePath().c_str()) != 0) return 0;

    uint32_t mask = 0;
    for (const FormatInfo& info : kFormats) {
        bool all = true;
        for (const wchar_t* extension : info.extensions)
            if (extension && !attached(m, extension)) all = false;
        if (all) mask |= formatBit(info.format);
    }
    return mask;
}

extern "C" int CadThumbsRegisteredElsewhere(int machine, wchar_t* out, int outChars)
{
    std::wstring path;
    if (!registeredPath(machine != 0, path) || _wcsicmp(path.c_str(), modulePath().c_str()) == 0) return 0;
    if (out && outChars > 0) lstrcpynW(out, path.c_str(), outChars);
    return 1;
}

extern "C" HRESULT WINAPI DllRegisterServer()
{
    return CadThumbsRegister(0, CADTHUMBS_ALL) ? S_OK : SELFREG_E_CLASS;
}

extern "C" HRESULT WINAPI DllUnregisterServer()
{
    CadThumbsUnregister(0);
    return S_OK;
}
