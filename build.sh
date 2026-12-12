#!/bin/sh
# Build IziDock with w64devkit. Run from the IziDock folder:  sh build.sh
set -e
cd "$(dirname "$0")"
windres izidock.rc -O coff -o izidock_res.o
gcc -O2 -s -municode -mwindows -Wall -o IziDock.exe izidock.c izidock_res.o \
    -lole32 -loleaut32 -lcomctl32 -lgdi32 -luser32 -lshell32 -lwinmm -ladvapi32
rm -f izidock_res.o
echo "Built IziDock.exe"
