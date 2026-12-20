#!/bin/sh
# Build IziDock with w64devkit. Run from the source folder:  sh build.sh
# If the sources sit in a folder named "source", IziDock.exe and IziTap.dll go
# one level up (next to IziDock.ini); otherwise they are built in place.
set -e
cd "$(dirname "$0")"
case "$(basename "$PWD")" in
    source) OUT=.. ;;
    *)      OUT=. ;;
esac
windres izidock.rc -O coff -o izidock_res.o
gcc -O2 -s -municode -mwindows -Wall -o "$OUT/IziDock.exe" izidock.c izidock_res.o \
    -lole32 -loleaut32 -lcomctl32 -lgdi32 -luser32 -lshell32 -lwinmm -ladvapi32 -lcomdlg32
rm -f izidock_res.o
# The transparency helper that IziDock loads into Explorer (built-in blur/clear).
# Explorer may still have the old one loaded: Windows allows renaming a DLL in
# use (not overwriting it), so move it aside first. The new one is used after
# Explorer restarts (PowerShell: Stop-Process -Name explorer -Force).
rm -f "$OUT/IziTap.old.dll" 2>/dev/null || true
if [ -f "$OUT/IziTap.dll" ]; then mv -f "$OUT/IziTap.dll" "$OUT/IziTap.old.dll" 2>/dev/null || true; fi
gcc -O2 -s -shared -Wall -o "$OUT/IziTap.dll" iztap.c -lole32 -loleaut32 -luuid
echo "Built $OUT/IziDock.exe and $OUT/IziTap.dll"
