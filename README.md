# IziDock

A tiny native rounded taskbar for Windows 11. It rounds the taskbar or splits
it into separate rounded segments (Widgets / Apps / Tray), so the taskbar
looks like a dock.

IziDock is inspired by [RoundedTB](https://github.com/torchgm/RoundedTB)
(and [Gniang's maintained fork](https://github.com/Gniang/RoundedTB)) and
offers the same settings (except "Show clock"). It is a rewrite in plain C
using only the Win32 API: no .NET runtime, a ~100 KB exe, near-zero startup
impact and very low CPU use.

What it adds:

- The Apps segment follows Windows' own icon animation when apps open and
  close (the slide curve was fitted from logs on build 26300.10075).
- Hover segments only appear over their own spot (hovering the apps doesn't
  bring up the tray), and sink away smoothly.
- "Start when I sign in" that works, with the taskbar rounded right after login.
- At startup (or when Explorer restarts), the taskbar shrinks smoothly into
  the dock instead of being cut at once.
- When a maximised window, Alt+Tab or Pause brings back the full taskbar, the
  dock expands into it smoothly, and shrinks back the same way.
- **Background activity hint:** when a program briefly opens a window (for
  example a startup tool popping up and closing again), its icon flashes on
  the taskbar and the dock pulses with it on both sides, so you can see that
  something just started in the background.

Tested on Windows 11 build 26300.10075, one 4K monitor at 200% scaling,
centred taskbar icons. Multi-monitor setups and other builds should work but
are untested; issues and feedback are welcome.

## Coming from TinyDock?

IziDock was called TinyDock until v1.0. Just run `IziDock.exe`: it closes a
running TinyDock, copies your `TinyDock.ini` settings and moves the "start
when I sign in" entry over. You can then delete `TinyDock.exe`.

## Download

Get `IziDock.exe` from the [Releases](../../releases) page. No installer:
put it in a folder of its own (settings are saved next to it) and run it.

Windows may show "Windows protected your PC" the first time you run it. That
is SmartScreen: the exe is new and not code-signed, so it has no reputation
yet. Click **More info**, then **Run anyway**. You can also build it yourself
from the source below.

## Build it yourself (w64devkit)

1. Download w64devkit from its official GitHub releases page
   (github.com/skeeto/w64devkit) and unzip it anywhere, e.g. `C:\w64devkit`.
2. Put the IziDock source in a folder, e.g. `C:\IziDock`.
3. Run `C:\w64devkit\w64devkit.exe`. A shell window opens.
4. In that shell:

       cd C:/IziDock
       sh build.sh

   This produces `IziDock.exe`.

## First run

1. Quit RoundedTB first (tray icon > Exit). Two tools shaping the
   taskbar at once will fight each other.
2. Run `IziDock.exe`. On first run the settings window opens.
3. Settings are saved in `IziDock.ini` next to the exe.

## Settings

Per segment (pick it with the buttons at the top):

- Segments: **Widgets (left)** = weather/news button, **Apps (centre)** =
  Start, Search, Task View and app icons (the dock), **Tray (right)** = tray
  icons, network, volume, clock
- **Visibility**: Always show / Only when hovered / Hidden
- **Corner radius**, **Top / Bottom margin** (inset from the taskbar edges)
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
- **Animate switching between the dock and the full taskbar**: the shrink-in
  at startup, and the expand/shrink when a maximised window, Alt+Tab or Pause
  brings back the full taskbar. Untick it to switch instantly.
- **Start IziDock when I sign in to Windows**: adds it to your user's startup
  list (no admin rights). If you move the IziDock folder, the entry is
  updated the next time you run IziDock from its new place.
- **Auto-hide**: leave as Windows has it / always show / auto-hide
- **Tray icon**: show or hide. If hidden, run `IziDock.exe` again to open
  the settings window.

Defaults: radius 7, margins 3, Apps always visible, Widgets and Tray only
when hovered.

## Tray menu

Right-click the tray icon: Settings, Pause, Exit. Double-click opens Settings.

## If something goes wrong

- `IziDock.exe /reset` stops IziDock and restores the normal taskbar.
- Restarting Explorer also restores the normal taskbar.
- `IziDock.exe /log` writes `IziDock.log` next to the exe, with every
  measurement and shape it applies. Attach it to an issue if something
  looks off.

## Licence

MIT, see [LICENSE](LICENSE).
