# Custom Font - v0.1.0 (Windows development source)

Mod ID: lenzip.custom-font
Target: Geometry Dash 2.2091, Geode SDK 6.1.0, Windows x64.

## Intended editor workflow

1. Select the ordinary level objects making up the first character. Press **Font** in the editor.
2. Enter a font name and a printable character, e.g. A. Save it. Repeat for other characters using the same font name. Select a previously saved font using the arrows.
3. Create a normal Text object and open Edit Object. Choose **Custom** to switch to the custom text dialog.
4. Select the saved font, enter text and adjust Kerning (the gap between adjacent glyphs in GD editor units).
5. Generate. The intended result is a collection of level objects at the original text position and removal of the original text object after successful generation.
6. To manage existing characters, press Font with nothing selected, choose a font, type a character and press Delete.

The local save container holds the font definitions and the last font/kerning, with no import/export or online service. Glyphs store serialized GD objects and editor geometry bounds. Their bottoms are aligned automatically; this currently does not provide independent descender offsets. Colour and group IDs are retained as numeric level object properties (not copied colour-channel definitions).

## Build

With Geode SDK 6.1.0, LLVM, CMake, Ninja, Visual Studio C++ tools and the matching Geode dependencies available, run:
    
    powershell -File .\build-windows.ps1

To build and install after closing Geometry Dash:
    
    powershell -File .\build-windows.ps1 -Install

The installer targets the existing Steam Geometry Dash installation on this PC and replaces only lenzip.custom-font.geode; the mod ID and saved font storage remain stable between builds.

## Validation status

Standalone font serialization, proportional layout, missing-character handling, negative spacing and coordinate translation tests passed. The Geode integration has NOT been compiled or tested in the game: the December SDK dependency cache was removed and the older cache lacked the required binding headers. GitHub access was unavailable from the build environment. No mod has been installed yet. The first in-game test should use a throwaway editor level. UI placement, visual boundaries, undo behavior, text conversion, and colour/group behavior need testing before use on important levels.

This is a local development project, not a GitHub release or Geode Index submission.

