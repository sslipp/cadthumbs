# CadThumbs

3D model thumbnails for Windows Explorer.

Install it once and STL, STEP, 3MF and other model files stop showing the icon
of whichever slicer or CAD program grabbed the extension last. You see the
part that is actually in the file instead.

![A folder of model files in Explorer](docs/explorer.png)

## Supported files

| Format | Extensions | Notes |
| --- | --- | --- |
| STL | `.stl` | binary and ASCII |
| STEP | `.step` `.stp` | with the colours of parts and faces |
| IGES | `.iges` `.igs` | |
| OpenCascade BREP | `.brep` `.brp` | |
| 3MF | `.3mf` | including the multi-part files Bambu Studio and OrcaSlicer write |
| Wavefront OBJ | `.obj` | geometry only, materials are ignored |
| PLY | `.ply` | ASCII and binary, vertex colours; point clouds are skipped |

## Install

Grab the latest files from the [releases page](https://github.com/sslipp/cadthumbs/releases).

**Installer** (`CadThumbs-x.y.z-setup.exe`). Installs for your user account and
does not ask for administrator rights. If you would rather have it for every
account on the PC, pick "all users" on the first page. Thumbnails are switched
on at the end of setup, there is nothing else to do.

**Portable** (`CadThumbs-x.y.z-portable.zip`). Unzip it to a folder that can
stay where it is, run `CadThumbs.exe` and press **Apply**. To get rid of it,
untick every file type, press Apply again and delete the folder.

The binaries are not code signed, so SmartScreen may show "Windows protected
your PC" the first time. *More info → Run anyway* gets you past it.

Needs 64-bit Windows 10 or 11.

### Not seeing thumbnails?

- Explorer only draws thumbnails in the *Medium icons* view and larger.
- Files Explorer has drawn before come out of its thumbnail cache. Open the
  settings and press **Refresh thumbnails** to empty the cache.
- *Folder Options → View → Always show icons, never thumbnails* has to be off.
  The settings window tells you if it is on.

## Settings

Start **CadThumbs Settings** from the Start menu (or `CadThumbs.exe` in the
portable folder).

![Settings window](docs/settings.png)

- which file types get thumbnails
- the colour used for models that have no colour of their own
- whether colours stored in the file are used
- outlines on or off
- the viewing direction: two isometric views, front, top, right
- transparent background or a solid colour
- a size limit for STEP / IGES / BREP files, because a huge assembly can keep a
  thumbnail busy for a long time (100 MB by default, 0 turns the limit off)
- whether the small icon of the associated program is kept in the corner of
  the thumbnail

The preview shows what you will get. Drop one of your own files on the window
to try the settings on it. Changes to the look only reach thumbnails that are
drawn after you press Apply; use *Refresh thumbnails* to redo the old ones.

## Command line

`CadThumbs.exe` doubles as a small command line tool, which is handy for
scripted installs or for making pictures of a batch of files.

```
CadThumbs.exe --register [--machine] [--formats N]   turn thumbnails on
CadThumbs.exe --unregister [--machine]               turn thumbnails off
CadThumbs.exe --render part.step part.png 512        draw a thumbnail into a PNG
CadThumbs.exe --clear-cache                          empty the Windows thumbnail cache
```

`--machine` registers for all users and needs an elevated prompt. `N` is a bit
mask: STL 1, STEP 2, IGES 4, BREP 8, OBJ 16, 3MF 32, PLY 64.

## How it works

Explorer asks a thumbnail handler for a bitmap whenever it needs to show a
file. CadThumbs is such a handler: one DLL, `cadthumbs.dll`, loaded by
Explorer's thumbnail host process only while it is drawing thumbnails. There
is no background service and nothing runs at startup.

Inside the DLL:

- small readers for the mesh formats (STL, OBJ, PLY, 3MF)
- [Open CASCADE Technology](https://dev.opencascade.org/) for STEP, IGES and
  BREP, which are exact surface descriptions and have to be tessellated first
- a software renderer that shades the model, picks out silhouettes and sharp
  edges, and anti-aliases the result. No GPU, no OpenGL or Direct3D context,
  so it behaves the same in a remote session or on a headless box.

`CadThumbs.exe` is only the settings window. It talks to the DLL through the
few C functions declared in [`include/cadthumbs.h`](include/cadthumbs.h),
which you can use from your own programs as well.

Registration is a handful of registry values under `HKEY_CURRENT_USER`
(`HKEY_LOCAL_MACHINE` for an all-users install). If another thumbnail handler
was registered for an extension, it is remembered and put back when CadThumbs
is switched off or uninstalled.

## Building from source

You need CMake 3.20+, Ninja and a 64-bit C++20 compiler. Releases are built
with MinGW-w64 GCC 15.

Without STEP / IGES support there is nothing else to prepare:

```
cmake -S . -B build -G Ninja -DCADTHUMBS_WITH_OCCT=OFF
cmake --build build
ctest --test-dir build
```

For the full build, OpenCascade has to be built as static libraries first.
`scripts/build-occt.ps1` downloads the 8.0.2 release and builds just the
toolkits that are needed. This is the slow part, give it an hour or two.

```
.\scripts\build-occt.ps1 -WorkDir D:\occt -Jobs 4
cmake -S . -B build -G Ninja -DOpenCASCADE_DIR=D:/occt/install/cmake
cmake --build build
ctest --test-dir build
```

The results are `build\bin\cadthumbs.dll` and `build\bin\CadThumbs.exe`.
`scripts/package.ps1` turns them into the portable zip and, if Inno Setup 6 is
installed, the installer.

A few helpers get built alongside the tests:

- `render_cli model out.png [size]` renders with the core library directly
- `com_test cadthumbs.dll [model]` loads the DLL and calls it through the same
  COM interfaces Explorer uses, without registering anything
- `shell_thumb file out.png` asks the Windows shell for a thumbnail, bypassing
  the cache, so you can check that a registered build is really picked up

## Limitations

- Thumbnails only. The Explorer preview pane (Alt+P) uses a different kind of
  handler, which this project does not provide.
- STEP files are tessellated coarsely on purpose, the picture is small. A
  large assembly still takes a few seconds the first time; after that
  Explorer has the result cached.
- OBJ materials and textures are not read.
- If a program you install later registers its own thumbnail handler for one
  of these extensions, it wins. Open the settings and press Apply to take the
  extension back.

## License

MIT, see [LICENSE](LICENSE).

The release binaries include Open CASCADE Technology (LGPL 2.1 with an
exception) and miniz (MIT). Details are in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
