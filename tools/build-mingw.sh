#!/bin/sh
# build-mingw.sh - construit DriverFacecam.exe complet avec MinGW-w64 depuis Linux (la CI MSVC, build.cmd, reste
# la reference) : FacecamVCam.dll (comme tools/check-mingw.sh), icone (tools/icons.py), ressources (windres : DLL
# en RCDATA 102, res/pixels-zoom100.txt en RCDATA 103, icone, version APP_VERSION, manifeste), puis l'exe
# statique. Sorties dans build/ (ignore par git). Echec si l'exe atteint 1 048 576 octets ou si l'un des deux
# binaires importe une DLL hors systeme.
# WebView2 : en-tete WebView2.h du SDK (paquet NuGet Microsoft.Web.WebView2, build/native/include), cherche dans
# WV2_INCLUDE ou, comme en CI, dans packages/ ; le chargeur statique n'existe pas pour MinGW, wv2mingw.c le
# remplace (page ui/index.html en RCDATA 101).
#   APP_VERSION=1.0.12 tools/build-mingw.sh      (0.0.0 par defaut)
#   WV2_INCLUDE=/chemin/include tools/build-mingw.sh
set -e
cd "$(dirname "$0")/.."
CC=x86_64-w64-mingw32-gcc
CXX=x86_64-w64-mingw32-g++
WINDRES=x86_64-w64-mingw32-windres
OBJDUMP=x86_64-w64-mingw32-objdump
DEFS="-I. -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00"
CFLAGS="-std=c11 -Wall -Wextra -Werror $DEFS"
CXXFLAGS="-std=c++17 -fno-exceptions -fno-rtti -O2 -Wall -Wextra -Werror $DEFS"
MAX=1048576
WV2_INCLUDE=${WV2_INCLUDE:-packages/Microsoft.Web.WebView2.1.0.3650.58/build/native/include}
if [ ! -f "$WV2_INCLUDE/WebView2.h" ]; then
    echo "WebView2.h absent de $WV2_INCLUDE (WV2_INCLUDE : dossier include du SDK WebView2)"
    exit 1
fi
# en-tetes WebView2 en -isystem : avertissements de l'en-tete genere ignores, pas ceux du projet
WV2="-isystem $WV2_INCLUDE -isystem tools/mingw"

APP_VERSION=${APP_VERSION:-0.0.0}
case "$APP_VERSION" in
    [0-9]*.[0-9]*.[0-9]*) ;;
    *) echo "APP_VERSION invalide : $APP_VERSION (attendu : 1.0.N)"; exit 1 ;;
esac
case "$APP_VERSION" in
    *[!0-9.]*|*..*|*.*.*.*) echo "APP_VERSION invalide : $APP_VERSION (attendu : 1.0.N)"; exit 1 ;;
esac
APP_VERSION_NUM="$(echo "$APP_VERSION" | tr . ,),0"

OUT=build
OBJ=$OUT/obj
RC=$OUT/rc
rm -rf "$OBJ" "$RC"
mkdir -p "$OBJ/dll" "$OBJ/exe" "$RC/res" "$RC/ui"

# 1. FacecamVCam.dll : meme liste de sources que DLL_C dans build.cmd et tools/check-mingw.sh
DLL_C="donnees.c journal.c uvc.c pipeline.c teinte.c echange.c calib.c propose.c mask.c zoom.c denoise.c denoise_sse2.c denoise_avx2.c reglages.c json.c instpur.c demarrage.c"
$CXX $CXXFLAGS -c vcam.cpp -o "$OBJ/dll/vcam.o"
DLL_OBJS="$OBJ/dll/vcam.o"
for f in $DLL_C; do
    o="$OBJ/dll/$(basename "$f" .c).o"
    $CC $CFLAGS -O2 -c "$f" -o "$o"
    DLL_OBJS="$DLL_OBJS $o"
done
$CXX -shared -o "$OUT/FacecamVCam.dll" $DLL_OBJS FacecamVCam.def -s -static -static-libgcc -static-libstdc++ \
    -lmfplat -lmf -lmfuuid -lole32 -loleaut32 -ladvapi32 -luuid

# 2. Icone, puis ressources compilees dans build/rc, ou tous les fichiers cites par le .rc sont recopies (page
#    comprise)
python3 tools/icons.py "$RC/DriverFacecam.ico" >/dev/null
cp DriverFacecam.rc app.manifest "$RC/"
cp res/pixels-zoom100.txt "$RC/res/"
cp ui/index.html "$RC/ui/"
cp "$OUT/FacecamVCam.dll" "$RC/"
cat > "$RC/version.h" <<EOF
/* version.h genere par tools/build-mingw.sh */
#define APP_VERSION "$APP_VERSION"
#define APP_VERSION_NUM $APP_VERSION_NUM
EOF
(cd "$RC" && $WINDRES -I. DriverFacecam.rc -O coff -o ../obj/exe/DriverFacecam.res.o)

# 3. DriverFacecam.exe : runtime statique, optimise en taille (comme /O1 de MSVC)
EXE_C="DriverFacecam.c install.c poignee.c instpur.c vcamreg.c facecam.c mfsys.c donnees.c journal.c reglages.c echange.c json.c uimsg.c lecteur.c ui.c wv2mingw.c update.c updater.c"
EXE_OBJS="$OBJ/exe/DriverFacecam.res.o"
for f in $EXE_C; do
    o="$OBJ/exe/$(basename "$f" .c).o"
    $CC $CFLAGS $WV2 -Os -DAPP_VERSION="\"$APP_VERSION\"" -c "$f" -o "$o"
    EXE_OBJS="$EXE_OBJS $o"
done
$CC -mwindows -municode -static -static-libgcc -s -o "$OUT/DriverFacecam.exe" $EXE_OBJS \
    -lsetupapi -lole32 -loleaut32 -luuid -lmfuuid -ltaskschd -lshell32 -ladvapi32 -luser32

# 4. Tailles, version inscrite, dependances
DLL_SIZE=$(wc -c < "$OUT/FacecamVCam.dll")
EXE_SIZE=$(wc -c < "$OUT/DriverFacecam.exe")
echo "FacecamVCam.dll : $DLL_SIZE octets"
echo "DriverFacecam.exe : $EXE_SIZE octets (version $APP_VERSION, limite $MAX)"
if [ "$EXE_SIZE" -ge "$MAX" ]; then
    echo "DriverFacecam.exe depasse 1 Mo"
    exit 1
fi
grep -q -a "$APP_VERSION" "$OUT/DriverFacecam.exe" || { echo "version $APP_VERSION absente de l'exe"; exit 1; }

# Seules des DLL du systeme : aucun runtime a installer, et rien que l'on puisse deposer a cote de l'exe
# (mfplat.dll et mf.dll sont chargees par l'exe depuis System32, voir mfsys.c).
deps() {
    $OBJDUMP -p "$1" | sed -n 's/^\tDLL Name: //p'
}
verifie() {
    nom=$1
    autorisees=$2
    liste=$(deps "$OUT/$nom")
    echo "$nom importe : $(echo $liste)"
    for d in $liste; do
        low=$(echo "$d" | tr 'A-Z' 'a-z')
        case " $autorisees " in
            *" $low "*) ;;
            *) case "$low" in
                   api-ms-win-*) ;;
                   *) echo "$nom : dependance non systeme : $d"; exit 1 ;;
               esac ;;
        esac
    done
}
verifie FacecamVCam.dll "kernel32.dll advapi32.dll ole32.dll oleaut32.dll mfplat.dll mf.dll msvcrt.dll ucrtbase.dll"
verifie DriverFacecam.exe "kernel32.dll advapi32.dll user32.dll shell32.dll ole32.dll oleaut32.dll setupapi.dll msvcrt.dll ucrtbase.dll"
echo "build-mingw OK : $OUT/DriverFacecam.exe"
