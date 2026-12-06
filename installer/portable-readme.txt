CadThumbs - portable version
============================

Thumbnails of 3D models (STL, STEP, IGES, BREP, 3MF, OBJ, PLY) in Windows
Explorer.

To turn it on
  1. Put this folder somewhere it can stay. Explorer loads cadthumbs.dll from
     here every time it needs a thumbnail, so don't run it from inside the
     zip or from a temporary folder.
  2. Start CadThumbs.exe and press Apply.

Nothing is installed and no administrator rights are needed: the program only
adds a few entries to the current user's registry so that Explorer knows where
the DLL is.

To turn it off
  Start CadThumbs.exe, untick every file type and press Apply
  (or run "CadThumbs.exe --unregister"). After that the folder can be deleted.

If you move the folder, start CadThumbs.exe from the new place and press
Apply once more.

Thumbnails show up in the "Medium icons" view and larger. Files that Explorer
has already drawn keep their old picture until the thumbnail cache is
refreshed - there is a button for that in the settings window.

https://github.com/sslipp/cadthumbs
