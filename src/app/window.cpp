#include "app.h"

#include "cadthumbs.h"
#include "version.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <memory>

// The settings window. Plain Win32, laid out by hand in 96-dpi units and
// scaled to whatever monitor it is on.

namespace {

enum Id : int {
    IdFormat = 100, // one per format, in mask-bit order
    IdModelColor = 120,
    IdFileColors,
    IdEdges,
    IdBadge,
    IdView,
    IdTransparent,
    IdSolid,
    IdBackColor,
    IdMaxSize,
    IdPreview,
    IdOpenFile,
    IdSample,
    IdStatus,
    IdApply,
    IdRefresh,
};

constexpr UINT kRendered = WM_APP + 1;
constexpr int kClientWidth = 664, kClientHeight = 452;
constexpr int kPreview = 240;

const wchar_t* const kFormatNames[] = { L"STL", L"STEP", L"IGES", L"BREP", L"OBJ", L"3MF", L"PLY" };
constexpr int kFormatCount = 7;
constexpr std::uint32_t kCadFormats = CADTHUMBS_STEP | CADTHUMBS_IGES | CADTHUMBS_BREP;

struct Item {
    HWND window;
    int x, y, w, h;
};

struct RenderJob {
    HWND window;
    unsigned generation;
    std::wstring path; // empty: the built-in sample
    CadThumbsSettings settings;
    int size;
};

struct RenderResult {
    unsigned generation;
    int size;
    bool ok;
    std::vector<std::uint8_t> pixels; // BGRX, already on a white background
    std::wstring error;
};

struct State {
    HINSTANCE instance = nullptr;
    HWND window = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    std::vector<Item> items;

    std::uint32_t modelColor = 0x8CA0B6;
    std::uint32_t background = 0xFFFFFF;
    bool machineScope = false; // installed for all users
    bool loading = false;      // filling the controls, ignore their notifications

    std::wstring previewPath;
    std::unique_ptr<RenderResult> preview;
    bool rendering = false;
};

State g;
std::atomic<unsigned> g_generation { 0 };
CRITICAL_SECTION g_renderLock;

int scale(int value) { return MulDiv(value, static_cast<int>(g.dpi), 96); }

HWND control(int id) { return GetDlgItem(g.window, id); }
bool checked(int id) { return SendMessageW(control(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
void check(int id, bool on) { SendMessageW(control(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }

HWND add(const wchar_t* type, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h, DWORD exStyle = 0)
{
    const HWND window = CreateWindowExW(exStyle, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g.window,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g.instance, nullptr);
    g.items.push_back({ window, x, y, w, h });
    return window;
}

void layout()
{
    if (g.font) DeleteObject(g.font);
    NONCLIENTMETRICSW metrics {};
    metrics.cbSize = sizeof metrics;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof metrics, &metrics, 0, g.dpi);
    g.font = CreateFontIndirectW(&metrics.lfMessageFont);

    for (const Item& item : g.items) {
        SendMessageW(item.window, WM_SETFONT, reinterpret_cast<WPARAM>(g.font), FALSE);
        SetWindowPos(item.window, nullptr, scale(item.x), scale(item.y), scale(item.w), scale(item.h),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    // a combo box sizes its closed part from the font; give the list room
    SendMessageW(control(IdView), CB_SETMINVISIBLE, 6, 0);
    InvalidateRect(g.window, nullptr, TRUE);
}

void createControls()
{
    constexpr DWORD kCheck = BS_AUTOCHECKBOX | WS_TABSTOP;
    constexpr DWORD kLabel = SS_LEFT | SS_CENTERIMAGE;

    add(L"BUTTON", L"Show thumbnails for", BS_GROUPBOX, -1, 12, 8, 352, 84);
    for (int i = 0; i < kFormatCount; ++i)
        add(L"BUTTON", kFormatNames[i], kCheck | (i == 0 ? WS_GROUP : 0), IdFormat + i, 28 + (i % 4) * 82, 32 + (i / 4) * 26, 76, 20);

    add(L"BUTTON", L"Appearance", BS_GROUPBOX, -1, 12, 100, 352, 256);
    int y = 124;
    add(L"STATIC", L"Model colour:", kLabel, -1, 28, y, 110, 24);
    add(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP | WS_GROUP, IdModelColor, 140, y, 56, 24);
    y += 32;
    add(L"BUTTON", L"Use the colours stored in the file, if it has any", kCheck, IdFileColors, 28, y, 320, 20);
    y += 26;
    add(L"BUTTON", L"Outline edges", kCheck, IdEdges, 28, y, 320, 20);
    y += 26;
    add(L"BUTTON", L"Hide the application badge in the corner", kCheck, IdBadge, 28, y, 320, 20);
    y += 32;
    add(L"STATIC", L"View:", kLabel, -1, 28, y, 110, 24);
    const HWND view = add(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IdView, 140, y, 160, 200);
    for (const wchar_t* name : { L"Isometric", L"Isometric, from the left", L"Front", L"Top", L"Right" })
        SendMessageW(view, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    y += 34;
    add(L"STATIC", L"Background:", kLabel, -1, 28, y, 110, 24);
    add(L"BUTTON", L"Transparent", BS_AUTORADIOBUTTON | WS_TABSTOP | WS_GROUP, IdTransparent, 140, y, 96, 24);
    add(L"BUTTON", L"Colour", BS_AUTORADIOBUTTON, IdSolid, 238, y, 60, 24);
    add(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP | WS_GROUP, IdBackColor, 300, y, 48, 24);
    y += 36;
    add(L"STATIC", L"Skip STEP / IGES files over", kLabel, -1, 28, y, 168, 24);
    const HWND size = add(L"EDIT", L"", ES_NUMBER | ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP | WS_GROUP, IdMaxSize, 198, y, 52, 24, WS_EX_CLIENTEDGE);
    SendMessageW(size, EM_SETLIMITTEXT, 5, 0);
    add(L"STATIC", L"MB (0 = never)", kLabel, -1, 258, y, 96, 24);

    add(L"BUTTON", L"Preview", BS_GROUPBOX, -1, 376, 8, 276, 348);
    add(L"STATIC", L"", SS_OWNERDRAW, IdPreview, 394, 32, kPreview, kPreview);
    add(L"BUTTON", L"Try a file\x2026", BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, IdOpenFile, 394, 284, 116, 28);
    add(L"BUTTON", L"Sample part", BS_PUSHBUTTON | WS_TABSTOP, IdSample, 518, 284, 116, 28);
    add(L"STATIC", L"or drop a model file on this window", SS_CENTER, -1, 394, 322, kPreview, 18);

    add(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, IdStatus, 14, 364, 636, 36);

    add(L"BUTTON", L"Refresh thumbnails\x2026", BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, IdRefresh, 12, 410, 150, 30);
    add(L"BUTTON", L"Apply", BS_DEFPUSHBUTTON | WS_TABSTOP, IdApply, 450, 410, 96, 30);
    add(L"BUTTON", L"Close", BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, 556, 410, 96, 30);
}

std::uint32_t formatMask()
{
    std::uint32_t mask = 0;
    for (int i = 0; i < kFormatCount; ++i)
        if (checked(IdFormat + i)) mask |= 1u << i;
    return mask;
}

CadThumbsSettings readControls()
{
    CadThumbsSettings s;
    CadThumbsDefaultSettings(&s);
    s.modelColor = g.modelColor;
    s.useFileColors = checked(IdFileColors);
    s.edges = checked(IdEdges);
    s.hideBadge = checked(IdBadge);
    const LRESULT view = SendMessageW(control(IdView), CB_GETCURSEL, 0, 0);
    s.view = view == CB_ERR ? 0 : static_cast<int>(view);
    s.transparent = checked(IdTransparent);
    s.background = g.background;
    s.maxCadFileMb = GetDlgItemInt(g.window, IdMaxSize, nullptr, FALSE);
    return s;
}

bool explorerShowsIconsOnly()
{
    DWORD value = 0, bytes = sizeof value;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"IconsOnly",
                 RRF_RT_REG_DWORD, nullptr, &value, &bytes);
    return value != 0;
}

void setStatus(const std::wstring& text) { SetWindowTextW(control(IdStatus), text.c_str()); }

void describeState()
{
    const std::uint32_t user = CadThumbsRegisteredFormats(0), machine = CadThumbsRegisteredFormats(1);
    std::wstring text;
    wchar_t other[MAX_PATH];
    if (user | machine) {
        text = machine && !user ? L"Thumbnails are on for all users of this PC." : L"Thumbnails are on.";
        text += L" They appear in the medium and larger icon views; files Explorer has already cached keep their old picture until you refresh.";
    } else if (CadThumbsRegisteredElsewhere(0, other, MAX_PATH) || CadThumbsRegisteredElsewhere(1, other, MAX_PATH)) {
        text = std::wstring(L"Another copy of CadThumbs is active (") + other + L"). Press Apply to use this one instead.";
    } else {
        text = L"Thumbnails are off. Pick the file types you want and press Apply.";
    }
    if (explorerShowsIconsOnly())
        text = L"Explorer is set to \x201C" L"Always show icons, never thumbnails\x201D (Folder Options \x2192 View), so no thumbnails are shown for any file type.";
    setStatus(text);
}

void setDirty(bool dirty) { EnableWindow(control(IdApply), dirty); }

// ---------------------------------------------------------------- preview

DWORD WINAPI renderThread(void* parameter)
{
    const std::unique_ptr<RenderJob> job(static_cast<RenderJob*>(parameter));
    auto result = std::make_unique<RenderResult>();
    result->generation = job->generation;
    result->size = job->size;
    result->ok = false;

    EnterCriticalSection(&g_renderLock);
    // If the user kept clicking, a newer job is already queued behind us.
    if (job->generation == g_generation.load()) {
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(job->size) * job->size * 4);
        wchar_t error[200] = L"";
        if (job->path.empty()) {
            const std::vector<std::uint8_t> model = sampleModel();
            result->ok = CadThumbsRenderMemory(model.data(), model.size(), L"sample.stl", job->size, &job->settings,
                                               pixels.data(), error, 200) != 0;
        } else {
            result->ok = CadThumbsRenderFile(job->path.c_str(), job->size, &job->settings, pixels.data(), error, 200) != 0;
        }
        if (result->ok) {
            // premultiplied pixels over white, the way a light Explorer window shows them
            for (std::size_t i = 0; i < pixels.size(); i += 4) {
                const unsigned rest = 255u - pixels[i + 3];
                for (int c = 0; c < 3; ++c) pixels[i + c] = static_cast<std::uint8_t>(std::min(255u, pixels[i + c] + rest));
            }
            result->pixels = std::move(pixels);
        } else {
            result->error = error;
        }
    }
    LeaveCriticalSection(&g_renderLock);

    RenderResult* raw = result.release();
    if (!PostMessageW(job->window, kRendered, 0, reinterpret_cast<LPARAM>(raw))) delete raw;
    return 0;
}

void startPreview()
{
    auto job = std::make_unique<RenderJob>();
    job->window = g.window;
    job->generation = ++g_generation;
    job->path = g.previewPath;
    job->settings = readControls();
    job->size = scale(kPreview);

    const HANDLE thread = CreateThread(nullptr, 0, renderThread, job.get(), 0, nullptr);
    if (!thread) return;
    job.release();
    CloseHandle(thread);
    g.rendering = true;
    if (!g.preview || !g.preview->ok) InvalidateRect(control(IdPreview), nullptr, TRUE);
}

void drawPreview(const DRAWITEMSTRUCT& item)
{
    const RECT& rect = item.rcItem;
    FillRect(item.hDC, &rect, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));

    if (g.preview && g.preview->ok) {
        BITMAPINFO info {};
        info.bmiHeader.biSize = sizeof info.bmiHeader;
        info.bmiHeader.biWidth = g.preview->size;
        info.bmiHeader.biHeight = -g.preview->size;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        const int width = rect.right - rect.left, height = rect.bottom - rect.top;
        SetStretchBltMode(item.hDC, HALFTONE);
        StretchDIBits(item.hDC, rect.left, rect.top, width, height, 0, 0, g.preview->size, g.preview->size,
                      g.preview->pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
    } else {
        std::wstring text = g.rendering ? L"Drawing\x2026" : L"No thumbnail";
        if (g.preview && !g.preview->ok && !g.preview->error.empty())
            text = L"No thumbnail for this file:\n" + g.preview->error;
        RECT inner = rect;
        InflateRect(&inner, -scale(12), -scale(12));
        const HGDIOBJ old = SelectObject(item.hDC, g.font);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, RGB(110, 110, 110));
        RECT measured = inner;
        DrawTextW(item.hDC, text.c_str(), -1, &measured, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
        inner.top += ((inner.bottom - inner.top) - (measured.bottom - measured.top)) / 2;
        DrawTextW(item.hDC, text.c_str(), -1, &inner, DT_CENTER | DT_WORDBREAK);
        SelectObject(item.hDC, old);
    }
    FrameRect(item.hDC, &rect, GetSysColorBrush(COLOR_ACTIVEBORDER));
}

void drawSwatch(const DRAWITEMSTRUCT& item, std::uint32_t rgb)
{
    RECT rect = item.rcItem;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    FillRect(item.hDC, &rect, GetSysColorBrush(COLOR_BTNFACE));
    FrameRect(item.hDC, &rect, GetSysColorBrush(disabled ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
    InflateRect(&rect, -scale(3), -scale(3));
    if (!disabled) {
        const HBRUSH brush = CreateSolidBrush(RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255));
        FillRect(item.hDC, &rect, brush);
        DeleteObject(brush);
    }
    if (item.itemState & ODS_FOCUS) {
        InflateRect(&rect, scale(1), scale(1));
        DrawFocusRect(item.hDC, &rect);
    }
}

bool pickColor(std::uint32_t& rgb)
{
    static COLORREF custom[16] = {};
    CHOOSECOLORW dialog {};
    dialog.lStructSize = sizeof dialog;
    dialog.hwndOwner = g.window;
    dialog.rgbResult = RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
    dialog.lpCustColors = custom;
    dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&dialog)) return false;
    rgb = static_cast<std::uint32_t>(GetRValue(dialog.rgbResult)) << 16 | static_cast<std::uint32_t>(GetGValue(dialog.rgbResult)) << 8 |
          GetBValue(dialog.rgbResult);
    return true;
}

void pickPreviewFile()
{
    wchar_t path[1024] = L"";
    OPENFILENAMEW dialog {};
    dialog.lStructSize = sizeof dialog;
    dialog.hwndOwner = g.window;
    dialog.lpstrFilter = L"3D models\0*.stl;*.step;*.stp;*.iges;*.igs;*.brep;*.brp;*.obj;*.3mf;*.ply\0All files\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = 1024;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&dialog)) return;
    g.previewPath = path;
    g.preview.reset();
    startPreview();
}

// ---------------------------------------------------------------- actions

void loadControls()
{
    g.loading = true;

    CadThumbsSettings s;
    CadThumbsLoadSettings(&s);
    g.modelColor = s.modelColor;
    g.background = s.background;
    check(IdFileColors, s.useFileColors);
    check(IdEdges, s.edges);
    check(IdBadge, s.hideBadge);
    SendMessageW(control(IdView), CB_SETCURSEL, static_cast<WPARAM>(s.view), 0);
    check(IdTransparent, s.transparent);
    check(IdSolid, !s.transparent);
    EnableWindow(control(IdBackColor), !s.transparent);
    SetDlgItemInt(g.window, IdMaxSize, s.maxCadFileMb, FALSE);

    const std::uint32_t user = CadThumbsRegisteredFormats(0), machine = CadThumbsRegisteredFormats(1);
    g.machineScope = machine && !user;
    const bool cad = CadThumbsHasCadSupport() != 0;
    // nothing registered yet: offer everything, the user only has to press Apply
    std::uint32_t mask = (user | machine) ? (user | machine) : static_cast<std::uint32_t>(CADTHUMBS_ALL);
    if (!cad) mask &= ~kCadFormats;
    for (int i = 0; i < kFormatCount; ++i) {
        check(IdFormat + i, (mask >> i) & 1);
        if (!cad && ((kCadFormats >> i) & 1)) EnableWindow(control(IdFormat + i), FALSE);
    }

    g.loading = false;
    setDirty(!(user | machine));
    describeState();
}

void apply()
{
    const CadThumbsSettings settings = readControls();
    if (!CadThumbsSaveSettings(&settings)) {
        MessageBoxW(g.window, L"The settings could not be saved.", L"CadThumbs", MB_ICONWARNING);
        return;
    }

    const std::uint32_t mask = formatMask();
    bool ok;
    if (g.machineScope) {
        // installed for everybody, so the registry keys belong to the machine
        ok = runElevated(g.window, mask ? L"--register --machine --formats " + std::to_wstring(mask) : L"--unregister --machine");
    } else {
        ok = mask ? CadThumbsRegister(0, mask) != 0 : CadThumbsUnregister(0) != 0;
    }
    if (!ok) {
        MessageBoxW(g.window, L"The file types could not be updated in the registry.", L"CadThumbs", MB_ICONWARNING);
        return;
    }
    setDirty(false);
    describeState();
}

void refreshThumbnails()
{
    const int answer = MessageBoxW(
        g.window,
        L"This empties the Windows thumbnail cache for your account, the same thing Disk Cleanup does.\n\n"
        L"Explorer will draw thumbnails again as you browse, for pictures and videos too, so folders may take a moment "
        L"to fill in the first time.\n\nContinue?",
        L"Refresh thumbnails", MB_OKCANCEL | MB_ICONQUESTION);
    if (answer != IDOK) return;

    const HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const bool ok = CadThumbsClearThumbnailCache() != 0;
    SetCursor(old);
    if (ok)
        setStatus(L"The thumbnail cache is empty. Press F5 in open Explorer windows to see fresh thumbnails.");
    else
        MessageBoxW(g.window,
                    L"Windows did not let the cache be cleared. Disk Cleanup (cleanmgr) \x2192 Thumbnails does the same job.",
                    L"CadThumbs", MB_ICONINFORMATION);
}

void onCommand(int id, int notification)
{
    if (g.loading) return;

    bool changed = false;
    switch (id) {
    case IdModelColor:
        changed = notification == BN_CLICKED && pickColor(g.modelColor);
        if (changed) InvalidateRect(control(IdModelColor), nullptr, TRUE);
        break;
    case IdBackColor:
        changed = notification == BN_CLICKED && pickColor(g.background);
        if (changed) InvalidateRect(control(IdBackColor), nullptr, TRUE);
        break;
    case IdTransparent:
    case IdSolid:
        EnableWindow(control(IdBackColor), checked(IdSolid));
        changed = notification == BN_CLICKED;
        break;
    case IdFileColors:
    case IdEdges:
        changed = notification == BN_CLICKED;
        break;
    case IdBadge:
        if (notification == BN_CLICKED) setDirty(true); // not part of the picture
        break;
    case IdView:
        changed = notification == CBN_SELCHANGE;
        break;
    case IdMaxSize:
        changed = notification == EN_CHANGE;
        break;
    case IdOpenFile:
        pickPreviewFile();
        break;
    case IdSample:
        g.previewPath.clear();
        startPreview();
        break;
    case IdApply:
        apply();
        break;
    case IDOK: // Enter
        if (IsWindowEnabled(control(IdApply))) apply();
        break;
    case IdRefresh:
        refreshThumbnails();
        break;
    case IDCANCEL:
        DestroyWindow(g.window);
        break;
    default:
        if (id >= IdFormat && id < IdFormat + kFormatCount && notification == BN_CLICKED) setDirty(true);
        break;
    }

    if (changed) {
        setDirty(true);
        startPreview();
    }
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_COMMAND:
        onCommand(LOWORD(wParam), HIWORD(wParam));
        return 0;

    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item.CtlID == IdPreview) drawPreview(item);
        else drawSwatch(item, item.CtlID == IdModelColor ? g.modelColor : g.background);
        return TRUE;
    }

    case kRendered: {
        std::unique_ptr<RenderResult> result(reinterpret_cast<RenderResult*>(lParam));
        if (result->generation == g_generation.load()) {
            g.preview = std::move(result);
            g.rendering = false;
            InvalidateRect(control(IdPreview), nullptr, FALSE);
        }
        return 0;
    }

    case WM_DROPFILES: {
        const HDROP drop = reinterpret_cast<HDROP>(wParam);
        wchar_t path[1024];
        if (DragQueryFileW(drop, 0, path, 1024)) {
            g.previewPath = path;
            g.preview.reset();
            startPreview();
        }
        DragFinish(drop);
        return 0;
    }

    case WM_DPICHANGED: {
        g.dpi = HIWORD(wParam);
        const RECT& suggested = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window, nullptr, suggested.left, suggested.top, suggested.right - suggested.left,
                     suggested.bottom - suggested.top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        startPreview();
        return 0;
    }

    case WM_CTLCOLORSTATIC:
        // keep labels on the window colour instead of the default white
        SetBkMode(reinterpret_cast<HDC>(wParam), TRANSPARENT);
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));

    case WM_ACTIVATE:
        // somebody may have changed things from another copy or the installer
        if (LOWORD(wParam) != WA_INACTIVE && g.window && !IsWindowEnabled(control(IdApply))) describeState();
        break;

    case WM_CLOSE:
        DestroyWindow(window);
        return 0;

    case WM_DESTROY:
        ++g_generation; // results still on their way are for nobody now
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int runWindow(HINSTANCE instance, int show, const std::wstring& initialFile)
{
    // one settings window is enough
    if (const HWND existing = FindWindowW(L"CadThumbsSettings", nullptr)) {
        ShowWindow(existing, SW_RESTORE);
        SetForegroundWindow(existing);
        return 0;
    }

    INITCOMMONCONTROLSEX controls { sizeof controls, ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);
    InitializeCriticalSection(&g_renderLock);

    g.instance = instance;
    g.previewPath = initialFile;

    WNDCLASSEXW type {};
    type.cbSize = sizeof type;
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    type.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                 GetSystemMetrics(SM_CYSMICON), 0));
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    type.lpszClassName = L"CadThumbsSettings";
    RegisterClassExW(&type);

    constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    g.window = CreateWindowExW(WS_EX_ACCEPTFILES, type.lpszClassName, L"CadThumbs " CADTHUMBS_VERSION_WSTRING, kStyle,
                               CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!g.window) return 1;

    g.dpi = GetDpiForWindow(g.window);
    RECT frame { 0, 0, scale(kClientWidth), scale(kClientHeight) };
    AdjustWindowRectExForDpi(&frame, kStyle, FALSE, WS_EX_ACCEPTFILES, g.dpi);
    SetWindowPos(g.window, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top, SWP_NOMOVE | SWP_NOZORDER);

    createControls();
    layout();
    loadControls();
    startPreview();

    ShowWindow(g.window, show);
    UpdateWindow(g.window);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(g.window, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
