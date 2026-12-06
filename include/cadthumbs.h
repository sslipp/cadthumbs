/*
 * Public C interface of cadthumbs.dll.
 *
 * Explorer talks to the DLL through COM (IThumbnailProvider). The functions
 * below expose the same renderer, the settings and the shell registration to
 * other programs - the settings application uses nothing else.
 */
#ifndef CADTHUMBS_H
#define CADTHUMBS_H

#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#if defined(CADTHUMBS_STATIC)
#define CADTHUMBS_API
#elif defined(CADTHUMBS_BUILD)
#define CADTHUMBS_API __declspec(dllexport)
#else
#define CADTHUMBS_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Bits for the format masks, in the order the formats are listed. */
enum {
    CADTHUMBS_STL = 1 << 0,
    CADTHUMBS_STEP = 1 << 1,
    CADTHUMBS_IGES = 1 << 2,
    CADTHUMBS_BREP = 1 << 3,
    CADTHUMBS_OBJ = 1 << 4,
    CADTHUMBS_3MF = 1 << 5,
    CADTHUMBS_PLY = 1 << 6,
    CADTHUMBS_ALL = (1 << 7) - 1
};

enum {
    CADTHUMBS_VIEW_ISO_RIGHT = 0,
    CADTHUMBS_VIEW_ISO_LEFT,
    CADTHUMBS_VIEW_FRONT,
    CADTHUMBS_VIEW_TOP,
    CADTHUMBS_VIEW_RIGHT
};

typedef struct CadThumbsSettings {
    uint32_t modelColor;    /* 0xRRGGBB, for models that carry no colour */
    int32_t useFileColors;  /* use colours stored in STEP / PLY files */
    int32_t edges;          /* draw outlines and sharp edges */
    int32_t view;           /* CADTHUMBS_VIEW_* */
    int32_t transparent;    /* transparent background */
    uint32_t background;    /* 0xRRGGBB, used when not transparent */
    uint32_t maxCadFileMb;  /* skip STEP/IGES/BREP files above this size, 0 = no limit */
    int32_t hideBadge;      /* no application icon in the corner of thumbnails */
} CadThumbsSettings;

CADTHUMBS_API const wchar_t* CadThumbsVersion(void);

/* Non-zero when the DLL was built with OpenCascade (STEP, IGES, BREP). */
CADTHUMBS_API int CadThumbsHasCadSupport(void);

CADTHUMBS_API void CadThumbsDefaultSettings(CadThumbsSettings* settings);
CADTHUMBS_API void CadThumbsLoadSettings(CadThumbsSettings* settings);
CADTHUMBS_API int CadThumbsSaveSettings(const CadThumbsSettings* settings);

/*
 * Renders `path` into `bgra`, which must hold size * size * 4 bytes
 * (premultiplied alpha, top row first). `settings` may be NULL to use the
 * saved ones. Returns non-zero on success; on failure `error` receives a
 * short description if it is not NULL.
 */
CADTHUMBS_API int CadThumbsRenderFile(const wchar_t* path, int size, const CadThumbsSettings* settings,
                                      uint8_t* bgra, wchar_t* error, int errorChars);

/* Same for a file that is already in memory. `name` only supplies the extension. */
CADTHUMBS_API int CadThumbsRenderMemory(const void* data, size_t bytes, const wchar_t* name, int size,
                                        const CadThumbsSettings* settings, uint8_t* bgra, wchar_t* error,
                                        int errorChars);

/* Same as CadThumbsRenderFile, but writes a PNG file. */
CADTHUMBS_API int CadThumbsRenderToPng(const wchar_t* path, const wchar_t* pngPath, int size,
                                       const CadThumbsSettings* settings, wchar_t* error, int errorChars);

/*
 * Shell registration. `machine` selects HKEY_LOCAL_MACHINE (needs elevation)
 * instead of the current user. `formats` is a CADTHUMBS_* mask; formats not
 * in the mask are unregistered, so passing 0 removes everything.
 */
CADTHUMBS_API int CadThumbsRegister(int machine, uint32_t formats);
CADTHUMBS_API int CadThumbsUnregister(int machine);

/* Mask of formats currently handled by this copy of the DLL. */
CADTHUMBS_API uint32_t CadThumbsRegisteredFormats(int machine);

/* Non-zero if a registration exists but points at a different DLL file. */
CADTHUMBS_API int CadThumbsRegisteredElsewhere(int machine, wchar_t* path, int pathChars);

/*
 * Empties the current user's thumbnail cache so that Explorer draws every
 * thumbnail again. This is what Disk Cleanup does for "Thumbnails"; it affects
 * all file types, not only ours.
 */
CADTHUMBS_API int CadThumbsClearThumbnailCache(void);

#ifdef __cplusplus
}
#endif

#endif /* CADTHUMBS_H */
