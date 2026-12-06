# Third-party software

CadThumbs itself is MIT licensed (see `LICENSE`). The released binaries also
contain the following libraries.

## Open CASCADE Technology 8.0.2

<https://dev.opencascade.org/> · <https://github.com/Open-Cascade-SAS/OCCT>

Used to read STEP, IGES and BREP files and to turn their surfaces into
triangles. `cadthumbs.dll` is statically linked against an unmodified build of
the 8.0.2 release.

Open CASCADE Technology is licensed under the GNU Lesser General Public
License version 2.1 with an additional exception. Both texts are in the
`licenses` folder:

- `licenses/OpenCASCADE-LGPL-2.1.txt`
- `licenses/OpenCASCADE-LGPL-exception.txt`

The LGPL gives you the right to replace the library with a version of your
own. Since everything else in the DLL is open source too, the way to do that
is to rebuild: `scripts/build-occt.ps1` builds the library exactly the way the
release was built, and the README describes how to build CadThumbs against it.

## miniz 3.1.2

<https://github.com/richgel999/miniz>

Used to unpack 3MF files and to write PNG images. MIT license, see
`licenses/miniz-MIT.txt`. The source is included in `third_party/miniz`.
