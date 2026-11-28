@echo off
rem build.cmd - compile et lance les tests purs (MSVC).
rem Code retour non nul a la premiere erreur. Les modules Windows et l'application s'ajoutent aux taches suivantes.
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
set "CFLAGS=/nologo /std:c11 /W4 /WX /utf-8 /I. /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /D_CRT_NONSTDC_NO_DEPRECATE"
if not exist tests\bin mkdir tests\bin

rem Tests purs : meme liste que tests/run.sh
for /f "usebackq tokens=1*" %%a in ("tests\pure.list") do (
    cl %CFLAGS% tests\%%a.c %%b /Fe:tests\bin\%%a.exe /Fo:tests\bin\
    if errorlevel 1 exit /b 1
    tests\bin\%%a.exe
    if errorlevel 1 exit /b 1
)

:fin
if not defined CI pause
exit /b 0
