# TinyDock

A small native replacement for RoundedTB. It rounds the Windows 11 taskbar or
splits it into separate rounded segments (Widgets / Apps / Tray), with the
same settings as RoundedTB except "Show clock".

## Build (w64devkit)

1. Download w64devkit from its official GitHub releases page
   (github.com/skeeto/w64devkit) and unzip it anywhere, e.g. `C:\w64devkit`.
2. Unzip this TinyDock folder, e.g. to `C:\TinyDock`.
3. Run `C:\w64devkit\w64devkit.exe`. A shell window opens.
4. In that shell:

       cd C:/TinyDock
       sh build.sh

   This produces `TinyDock.exe` (no installer, no other files needed).

## First run

1. Quit RoundedTB first (tray icon > Exit). Two tools shaping the
   taskbar at once will fight each other.
2. Run `TinyDock.exe`. On first run the settings window opens.
3. Settings are saved in `TinyDock.ini` next to the exe.

## Settings

Per segment (pick Widgets / Apps / Tray with the buttons at the top):

- **Visibility**: Always show / Only when hovered / Hidden
- **Corner radius**, **Top / Bottom margin** (inset from the taskbar edges)
- Segments: **Widgets (left)** = weather/news button, **Apps (centre)** =
  Start, Search, Task View and app icons (the dock), **Tray (right)** = tray
  icons, network, volume, clock
- **Left / Right padding**: extra space added around the segment's icons
  (margins shrink a segment, padding grows it)
- **Width**: fixed segment width in pixels (0 = automatic)

Global:

- **Split taskbar into segments (dock mode)**: when off, the whole taskbar
  becomes one rounded bar using the Apps segment's radius and margins
- **When a window is maximised, restore the taskbar**
- **When Alt+Tab or Win+Tab is pressed, restore the taskbar**
- **Improve compatibility with TranslucentTB and other mods**: re-applies
  the shape every second (may flicker slightly)
- **Auto-hide**: leave as Windows has it / always show / auto-hide
- **Tray icon**: show or hide. If hidden, run `TinyDock.exe` again to open
  the settings window.

Defaults: radius 7, margins 3, Apps always visible, Widgets and Tray only
when hovered.

## Tray menu

Right-click the tray icon: Settings, Pause, Exit. Double-click opens Settings.

## If something goes wrong

- `TinyDock.exe /reset` stops TinyDock and restores the normal taskbar.
- Restarting Explorer also restores the normal taskbar.

## Start with Windows

Tick **Start TinyDock when I sign in to Windows** in the settings window and
click Apply. This adds TinyDock to your user's startup list (no admin rights);
it then also appears in Task Manager > Startup apps. If you move
TinyDock.exe to another folder, untick and re-tick it so the path updates.
