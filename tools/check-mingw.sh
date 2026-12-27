#!/bin/sh
# check-mingw.sh - verifie que le code Windows compile sans avertissement (MinGW) et que tout se lie :
# FacecamVCam.dll d'essai (meme liste de sources que build.cmd) et tests/test_win.exe (non lance : CI).
# La reference reste MSVC en CI (build.cmd). L'exe complet se construit avec tools/build-mingw.sh.
# ui.c et wv2mingw.c demandent l'en-tete WebView2.h du SDK : WV2_INCLUDE, ou packages/ comme en CI.
set -e
cd "$(dirname "$0")/.."
CC=x86_64-w64-mingw32-gcc
CXX=x86_64-w64-mingw32-g++
OBJDUMP=x86_64-w64-mingw32-objdump
DEFS="-I. -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00"
CFLAGS="-std=c11 -O2 -Wall -Wextra -Werror $DEFS"
CXXFLAGS="-std=c++17 -fno-exceptions -fno-rtti -O2 -Wall -Wextra -Werror $DEFS"
WV2_INCLUDE=${WV2_INCLUDE:-packages/Microsoft.Web.WebView2.1.0.3650.58/build/native/include}
if [ ! -f "$WV2_INCLUDE/WebView2.h" ]; then
    echo "WebView2.h absent de $WV2_INCLUDE (WV2_INCLUDE : dossier include du SDK WebView2)"
    exit 1
fi
WV2="-isystem $WV2_INCLUDE -isystem tools/mingw"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

# Modules Windows et colle C++ : compilation seule
for f in journal.c donnees.c uvc.c tests/test_win.c instpur.c poignee.c mfsys.c facecam.c vcamreg.c install.c DriverFacecam.c \
         uimsg.c lecteur.c ui.c wv2mingw.c \
         update.c updater.c; do
    $CC $CFLAGS $WV2 -c "$f" -o "$OUT/check.o"
    echo "mingw OK : $f"
done
$CXX $CXXFLAGS -c vcam.cpp -o "$OUT/vcam.o"
echo "mingw OK : vcam.cpp"

# DLL d'essai : sources C du module (meme liste que DLL_C dans build.cmd) et vcam.cpp
DLL_C="donnees.c journal.c uvc.c pipeline.c teinte.c echange.c calib.c propose.c mask.c zoom.c denoise.c denoise_sse2.c denoise_avx2.c reglages.c json.c instpur.c demarrage.c"
OBJS="$OUT/vcam.o"
for f in $DLL_C; do
    o="$OUT/$(basename "$f" .c).o"
    $CC $CFLAGS -c "$f" -o "$o"
    OBJS="$OBJS $o"
done
$CXX -shared -o "$OUT/FacecamVCam.dll" $OBJS FacecamVCam.def -s -static -static-libgcc -static-libstdc++ \
    -lmfplat -lmf -lmfuuid -lole32 -loleaut32 -ladvapi32 -luuid
echo "mingw OK : FacecamVCam.dll liee ($(wc -c < "$OUT/FacecamVCam.dll") octets)"

# Exports attendus, et seulement des DLL du systeme en dependance
EXPORTS=$($OBJDUMP -p "$OUT/FacecamVCam.dll" | sed -n '/\[Ordinal\/Name Pointer\] Table/,/^$/p')
for e in DllGetClassObject DllCanUnloadNow DllRegisterServer DllUnregisterServer; do
    echo "$EXPORTS" | grep -q "\] $e\$" || { echo "export manquant : $e"; exit 1; }
done
DEPS=$($OBJDUMP -p "$OUT/FacecamVCam.dll" | sed -n 's/^\tDLL Name: //p')
echo "dependances : $(echo $DEPS)"
for d in $DEPS; do
    case $(echo "$d" | tr 'A-Z' 'a-z') in
        kernel32.dll|advapi32.dll|ole32.dll|oleaut32.dll|mfplat.dll|mf.dll|msvcrt.dll|ucrtbase.dll|api-ms-win-*) ;;
        *) echo "dependance non systeme : $d"; exit 1 ;;
    esac
done

# Tests Windows : edition de liens seulement
$CC $CFLAGS tests/test_win.c donnees.c journal.c uvc.c reglages.c echange.c json.c instpur.c poignee.c -o "$OUT/test_win.exe" -ladvapi32
echo "mingw OK : tests/test_win.exe lie"
