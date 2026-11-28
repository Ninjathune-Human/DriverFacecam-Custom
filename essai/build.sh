#!/bin/sh
# Compilation croisee (Linux -> Windows x64) avec MinGW-w64.
set -e
cd "$(dirname "$0")"
mkdir -p build
CXX=x86_64-w64-mingw32-g++
FLAGS="-std=c++17 -O3 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type -Wno-delete-non-virtual-dtor -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00"
LIBS="-static -static-libgcc -static-libstdc++ -lmfplat -lmf -lmfreadwrite -lmfuuid -lole32 -loleaut32 -luuid -ladvapi32 -lshell32"
$CXX $FLAGS -shared -o build/FacecamVCam.dll src/vcam_dll.cpp src/mask.cpp src/denoise.cpp src/FacecamVCam.def $LIBS -s
$CXX $FLAGS -municode -o build/FacecamVCamSetup.exe src/setup.cpp $LIBS -lwevtapi -lcfgmgr32 -s
# Livraison : la DLL et l'outil sous les noms qui choisissent son mode au double-clic.
mkdir -p livraison
cp build/FacecamVCam.dll livraison/
for mode in Installer5 Relance Verif Verif3; do cp build/FacecamVCamSetup.exe "livraison/FacecamVCam-$mode.exe"; done
