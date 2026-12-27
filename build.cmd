@echo off
rem build.cmd - compile et lance les tests (purs, puis modules Windows), puis FacecamVCam.dll et
rem DriverFacecam.exe qui la contient (MSVC). Code retour non nul a la premiere erreur.
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
rem Sur un poste ou VS est deja initialise, cl est peut-etre deja dans le PATH.
if not exist "%VSWHERE%" (
    where cl >nul 2>nul && goto :compile
    echo vswhere.exe introuvable : Visual Studio n'est pas installe.
    exit /b 1
)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo Aucune installation de Visual Studio trouvee.
    exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

:compile
rem SDK WebView2 (en-tete et chargeur statique) : nuget install Microsoft.Web.WebView2 -Version 1.0.3650.58 -OutputDirectory packages
set "WV2=packages\Microsoft.Web.WebView2.1.0.3650.58\build\native"
if not exist "%WV2%\include\WebView2.h" (
    echo SDK WebView2 absent : %WV2%
    exit /b 1
)
set "CFLAGS=/nologo /std:c11 /W4 /WX /utf-8 /I. /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /D_CRT_NONSTDC_NO_DEPRECATE"
if not exist tests\bin mkdir tests\bin

rem Tests purs : meme liste que tests/run.sh
for /f "usebackq tokens=1*" %%a in ("tests\pure.list") do (
    cl %CFLAGS% tests\%%a.c %%b /Fe:tests\bin\%%a.exe /Fo:tests\bin\
    if errorlevel 1 exit /b 1
    tests\bin\%%a.exe
    if errorlevel 1 exit /b 1
)

rem Tests des modules Windows (donnees, journal, commandes UVC, fichiers par poignee), dans un dossier temporaire
set "WIN_SRC=donnees.c journal.c uvc.c reglages.c echange.c json.c instpur.c poignee.c"
cl %CFLAGS% tests\test_win.c %WIN_SRC% /Fe:tests\bin\test_win.exe /Fo:tests\bin\ /link advapi32.lib
if errorlevel 1 exit /b 1
tests\bin\test_win.exe
if errorlevel 1 exit /b 1

rem Module de la camera virtuelle : runtime statique (/MT), C en /O2, colle C++ sans exceptions ni RTTI.
rem Meme liste de sources C que tools/check-mingw.sh.
set "CXXFLAGS=/nologo /std:c++17 /EHs-c- /GR- /W4 /WX /utf-8 /I. /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /D_CRT_NONSTDC_NO_DEPRECATE"
set "DLL_C=donnees.c journal.c uvc.c pipeline.c teinte.c echange.c calib.c propose.c mask.c zoom.c denoise.c denoise_sse2.c denoise_avx2.c reglages.c json.c instpur.c demarrage.c"
if exist obj\dll rmdir /s /q obj\dll
mkdir obj\dll
cl %CFLAGS% /O2 /MT /c %DLL_C% /Fo:obj\dll\
if errorlevel 1 exit /b 1
cl %CXXFLAGS% /O2 /MT /c vcam.cpp /Fo:obj\dll\
if errorlevel 1 exit /b 1
cl /nologo /LD /MT obj\dll\*.obj /Fe:FacecamVCam.dll /link /DEF:FacecamVCam.def mfplat.lib mf.lib mfuuid.lib ole32.lib oleaut32.lib advapi32.lib uuid.lib
if errorlevel 1 exit /b 1
for %%f in (FacecamVCam.dll) do echo FacecamVCam.dll : %%~zf octets

rem Dependances : seulement des DLL du systeme (aucun runtime Visual C++ a installer)
dumpbin /nologo /dependents FacecamVCam.dll > obj\dll\dependances.txt
if errorlevel 1 exit /b 1
type obj\dll\dependances.txt
findstr /i /r /c:"^ .*\.dll" obj\dll\dependances.txt | findstr /i /v /c:"KERNEL32.dll" /c:"ADVAPI32.dll" /c:"ole32.dll" /c:"OLEAUT32.dll" /c:"MFPlat.DLL" /c:"MF.dll" > obj\dll\autres.txt
for %%f in (obj\dll\autres.txt) do if %%~zf gtr 0 (
    echo FacecamVCam.dll depend de DLL non systeme :
    type obj\dll\autres.txt
    exit /b 1
)

rem Application : DriverFacecam.exe, avec FacecamVCam.dll (ci-dessus) en ressource. Runtime statique (/MT),
rem optimise en taille (/O1), version 1.0.N en CI et 0.0.0 en local. Media Foundation est chargee depuis
rem System32 a l'execution (mfsys.c) : ni mfplat.lib ni mf.lib ni mfreadwrite.lib ; RtlGetVersion et
rem DwmSetWindowAttribute par GetProcAddress : ni ntdll.lib ni dwmapi.lib. WebView2 lie en statique.
if not defined APP_VERSION set "APP_VERSION=0.0.0"
set "APP_VERSION_NUM=%APP_VERSION:.=,%,0"
if exist obj\exe rmdir /s /q obj\exe
mkdir obj\exe
rc /nologo /DAPP_VERSION=\"%APP_VERSION%\" /DAPP_VERSION_NUM=%APP_VERSION_NUM% /fo obj\exe\DriverFacecam.res DriverFacecam.rc
if errorlevel 1 exit /b 1
set "APP_SRC=DriverFacecam.c install.c poignee.c instpur.c vcamreg.c facecam.c mfsys.c donnees.c journal.c reglages.c echange.c json.c uimsg.c lecteur.c ui.c update.c updater.c"
set "APP_LIBS=user32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib mfuuid.lib taskschd.lib setupapi.lib advapi32.lib"
cl %CFLAGS% /O1 /MT /DAPP_VERSION=\"%APP_VERSION%\" /I"%WV2%\include" %APP_SRC% obj\exe\DriverFacecam.res /Fe:DriverFacecam.exe /Fo:obj\exe\ /link /MANIFEST:NO /SUBSYSTEM:WINDOWS %APP_LIBS% "%WV2%\x64\WebView2LoaderStatic.lib"
if errorlevel 1 exit /b 1
for %%f in (DriverFacecam.exe) do (
    echo DriverFacecam.exe : %%~zf octets
    if %%~zf geq 1048576 (
        echo DriverFacecam.exe depasse 1 Mo ^(1 048 576 octets^)
        exit /b 1
    )
)

rem Dependances de l'exe : seulement des DLL du systeme, toutes connues de Windows (KnownDLLs)
dumpbin /nologo /dependents DriverFacecam.exe > obj\exe\dependances.txt
if errorlevel 1 exit /b 1
type obj\exe\dependances.txt
findstr /i /r /c:"^ .*\.dll" obj\exe\dependances.txt | findstr /i /v /c:"KERNEL32.dll" /c:"ADVAPI32.dll" /c:"USER32.dll" /c:"SHELL32.dll" /c:"ole32.dll" /c:"OLEAUT32.dll" /c:"SETUPAPI.dll" > obj\exe\autres.txt
for %%f in (obj\exe\autres.txt) do if %%~zf gtr 0 (
    echo DriverFacecam.exe depend de DLL non systeme :
    type obj\exe\autres.txt
    exit /b 1
)

:fin
if not defined CI pause
exit /b 0
