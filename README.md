# IziDock

A tiny rounded taskbar for Windows 11. It turns the taskbar into a dock:
rounded segments for Widgets, Apps and Tray, with built-in blur and tint.

![IziDock with built-in blur and a light green tint, and its settings window](https://github.com/user-attachments/assets/01e8eea6-bd91-4287-827f-f580bb9d459a)

- Rounded single bar or separate segments, each always shown, shown on hover, or hidden
- Smooth animations that follow Windows' own icon movement
- Built-in transparency: blur slider and tint colour with its own strength
- Works with the taskbar at the bottom, top, left or right
- Plain C and Win32: a ~100 KB exe, near-zero CPU use

Inspired by [RoundedTB](https://github.com/torchgm/RoundedTB).

## Download

Get `IziDock.exe` and `IziTap.dll` from [Releases](../../releases), put them
in one folder and run `IziDock.exe`. Settings are saved next to them.
`IziTap.dll` is the helper for the built-in transparency.

## Build

With [w64devkit](https://github.com/skeeto/w64devkit), in the source folder:

    sh build.sh

## Licence

MIT, see [LICENSE](LICENSE).
