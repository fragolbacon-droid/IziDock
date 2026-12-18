#!/bin/sh
# Build IziDock with w64devkit. Run from the IziDock folder:  sh build.sh
set -e
cd "$(dirname "$0")"
windres izidock.rc -O coff -o izidock_res.o
gcc -O2 -s -municode -mwindows -Wall -o IziDock.exe izidock.c izidock_res.o \
    -lole32 -loleaut32 -lcomctl32 -lgdi32 -luser32 -lshell32 -lwinmm -ladvapi32 -lcomdlg32
rm -f izidock_res.o
# The transparency helper that IziDock loads into Explorer (built-in blur/clear).
# Explorer may still have the old one loaded: Windows allows renaming a DLL in
# use (not overwriting it), so move it aside first. The new one is used after
# Explorer restarts (PowerShell: Stop-Process -Name explorer -Force).
rm -f IziTap.old.dll 2>/dev/null || true
if [ -f IziTap.dll ]; then mv -f IziTap.dll IziTap.old.dll 2>/dev/null || true; fi
gcc -O2 -s -shared -Wall -o IziTap.dll iztap.c -lole32 -loleaut32 -luuid
echo "Built IziDock.exe and IziTap.dll"
