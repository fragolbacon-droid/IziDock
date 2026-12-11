#!/bin/sh
# Build TinyDock with w64devkit. Run from the TinyDock folder:  sh build.sh
set -e
cd "$(dirname "$0")"
windres tinydock.rc -O coff -o tinydock_res.o
gcc -O2 -s -municode -mwindows -Wall -o TinyDock.exe tinydock.c tinydock_res.o \
    -lole32 -loleaut32 -lcomctl32 -lgdi32 -luser32 -lshell32 -lwinmm -ladvapi32
rm -f tinydock_res.o
echo "Built TinyDock.exe"
