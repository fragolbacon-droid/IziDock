# IziDock

A tiny native rounded taskbar for Windows 11. It rounds the taskbar or splits
it into separate rounded segments (Widgets / Apps / Tray), so the taskbar
looks like a dock.

![IziDock with built-in blur and a light green tint, and its settings window](https://github.com/user-attachments/assets/01e8eea6-bd91-4287-827f-f580bb9d459a)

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
- Built-in transparency, so TranslucentTB isn't needed: a **Blur** slider from
  fully clear to fully blurred, and a tint colour laid evenly over it with its
  own opacity. It stays inside the rounded segments.

## Built-in transparency

Tick **Built-in transparency** in the settings, then:

- **Blur**: how much of the frosted layer shows, from 0% (fully clear) to
  100% (fully blurred).
- **Tint colour** and **Tint strength**: an even sheet of colour over the
  whole taskbar, on top of the blur. The strength is its opacity: 0% = no
  colour, 50% = half colour, 100% = solid colour.

Everything previews live; **Apply** keeps it.

The taskbar can be at the bottom, top, left or right (Settings → Personalisation
→ Taskbar → Taskbar behaviours): the segments and the transparency follow it.
On a side taskbar the settings keep their names: "Widgets (left)" is the
segment at the top end, "Tray (right)" the one at the bottom end, the paddings
are the gaps at a segment's two ends and the margins the gaps from the long
edges. On a side taskbar Windows decides where the icons sit and the dock follows
them: newer builds (26300) centre them, 25H2 (26200) stacks them from the top. Quit TranslucentTB first: two tools
setting the taskbar's look at once will fight each other.

How it works: the taskbar window is made see-through (the clear base), and
Windows' own taskbar background, an acrylic blur drawn inside Explorer, gets
its tint turned off and is faded by the slider. That background can only be
changed from inside Explorer, so IziDock loads a small helper, `IziTap.dll`,
into Explorer through Windows' XAML diagnostics interface (the same mechanism
Visual Studio's Live Visual Tree uses). Keep `IziTap.dll` next to
`IziDock.exe`. When IziDock pauses or quits, or the option is switched off,
Windows' normal look comes straight back. The helper stays idle in Explorer
until Explorer restarts.

Some antivirus tools may flag `IziTap.dll`: loading code into Explorer is
unusual, even through Windows' own diagnostics interface. The full source is
in `iztap.c`, and you can build it yourself. If you'd rather not use the
helper, leave **Built-in transparency** unticked: IziDock then never loads it.

To update: quit IziDock, replace `IziDock.exe` and `IziTap.dll`, then restart
Explorer (PowerShell: `Stop-Process -Name explorer -Force`) so the new helper
is used, and start IziDock again.

Tested on Windows 11 build 26300.10075, one 4K monitor at 200% scaling,
centred taskbar icons. Multi-monitor setups and other builds should work but
are untested; issues and feedback are welcome.

## Coming from TinyDock?

IziDock was called TinyDock until v1.0. Just run `IziDock.exe`: it closes a
running TinyDock, copies your `TinyDock.ini` settings and moves the "start
when I sign in" entry over. You can then delete `TinyDock.exe`.

## Download

Get `IziDock.exe` and `IziTap.dll` (or the zip with both) from the
[Releases](../../releases) page. No installer: put them together in a folder
of their own (settings are saved next to them) and run `IziDock.exe`.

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

   This produces `IziDock.exe` and `IziTap.dll` (the transparency helper).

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
