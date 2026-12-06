#include "app.h"

#include "cadthumbs.h"
#include "version.h"

#include <shellapi.h>

#include <cwchar>

namespace {

// A GUI program has no console of its own. When started from a terminal we
// borrow the parent's so that the command line switches can report something.
void say(const std::wstring& text)
{
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    static HANDLE console = INVALID_HANDLE_VALUE;
    if (!out || out == INVALID_HANDLE_VALUE) {
        if (console == INVALID_HANDLE_VALUE && AttachConsole(ATTACH_PARENT_PROCESS))
            console = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        out = console;
    }
    if (!out || out == INVALID_HANDLE_VALUE) return;

    const std::wstring line = text + L"\r\n";
    DWORD mode = 0, written = 0;
    if (GetConsoleMode(out, &mode)) {
        WriteConsoleW(out, line.c_str(), static_cast<DWORD>(line.size()), &written, nullptr);
    } else {
        const int length = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
        std::string utf8(static_cast<std::size_t>(length), '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()), utf8.data(), length, nullptr, nullptr);
        WriteFile(out, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    }
}

const wchar_t kUsage[] =
    L"CadThumbs " CADTHUMBS_VERSION_WSTRING L" - 3D model thumbnails for Windows Explorer\r\n"
    L"\r\n"
    L"  CadThumbs.exe                             open the settings window\r\n"
    L"  CadThumbs.exe --register [--machine] [--formats N]\r\n"
    L"                                            turn thumbnails on (N is a bit mask of file types)\r\n"
    L"  CadThumbs.exe --unregister [--machine]    turn thumbnails off\r\n"
    L"  CadThumbs.exe --render <model> <png> [size]\r\n"
    L"                                            draw a thumbnail into a PNG file\r\n"
    L"  CadThumbs.exe --clear-cache               empty the Windows thumbnail cache\r\n"
    L"\r\n"
    L"--machine applies to all users and needs administrator rights.";

bool is(const wchar_t* argument, const wchar_t* name) { return _wcsicmp(argument, name) == 0; }

} // namespace

int runCommandLine(int argc, wchar_t** argv)
{
    bool machine = false, formatsGiven = false;
    std::uint32_t formats = CADTHUMBS_ALL;
    for (int i = 2; i < argc; ++i) {
        if (is(argv[i], L"--machine")) machine = true;
        if (is(argv[i], L"--formats") && i + 1 < argc) {
            formats = static_cast<std::uint32_t>(std::wcstoul(argv[i + 1], nullptr, 0)) & CADTHUMBS_ALL;
            formatsGiven = true;
        }
    }
    // Installing over an older copy should not bring back file types the
    // user has switched off.
    if (!formatsGiven) {
        if (const std::uint32_t current = CadThumbsRegisteredFormats(machine)) formats = current;
    }

    const wchar_t* command = argv[1];
    if (is(command, L"--register")) {
        if (CadThumbsRegister(machine, formats)) {
            say(L"Thumbnails are on.");
            return 0;
        }
        say(machine ? L"Could not write to the registry. Run this from an administrator prompt." : L"Could not write to the registry.");
        return 1;
    }
    if (is(command, L"--unregister")) {
        CadThumbsUnregister(machine);
        say(L"Thumbnails are off.");
        return 0;
    }
    if (is(command, L"--render")) {
        if (argc < 4) {
            say(kUsage);
            return 2;
        }
        int size = argc > 4 ? _wtoi(argv[4]) : 256;
        if (size < 16 || size > 2048) size = 256;
        wchar_t error[256] = L"";
        if (!CadThumbsRenderToPng(argv[2], argv[3], size, nullptr, error, 256)) {
            say(std::wstring(L"Failed: ") + error);
            return 1;
        }
        return 0;
    }
    if (is(command, L"--clear-cache")) {
        const bool ok = CadThumbsClearThumbnailCache() != 0;
        say(ok ? L"Thumbnail cache cleared." : L"Could not clear the thumbnail cache.");
        return ok ? 0 : 1;
    }
    if (is(command, L"--version")) {
        say(CADTHUMBS_VERSION_WSTRING);
        return 0;
    }
    say(kUsage);
    return is(command, L"--help") || is(command, L"-h") || is(command, L"/?") ? 0 : 2;
}

bool runElevated(HWND owner, const std::wstring& arguments)
{
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);

    SHELLEXECUTEINFOW info {};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.hwnd = owner;
    info.lpVerb = L"runas";
    info.lpFile = self;
    info.lpParameters = arguments.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) return false;

    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return code == 0;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1 && (argv[1][0] == L'-' || is(argv[1], L"/?"))) return runCommandLine(argc, argv);
    return runWindow(instance, show, argv && argc > 1 ? argv[1] : L"");
}
