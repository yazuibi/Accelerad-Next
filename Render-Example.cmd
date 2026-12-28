@echo off
setlocal DisableDelayedExpansion
set "base=%~dp0"
if not exist "%base%bin\accelerad_rpict.exe" goto :unbuilt
if not exist "%base%results\." mkdir "%base%results" 2>nul
if not exist "%base%results\." goto :unwritable
:newdir
set "dest=%base%results\studio-%RANDOM%-%RANDOM%"
if exist "%dest%" goto :newdir
mkdir "%dest%" || goto :unwritable
pushd "%base%examples" || goto :err
echo Compiling the daylight example...
"%base%bin\oconv.exe" -f studio.rad daylight.rad >"%dest%\studio.oct" 2>"%dest%\compile.log"
if errorlevel 1 goto :poperr
echo Rendering on the GPU. The first run can take a few minutes...
"%base%bin\accelerad_rpict.exe" -g+ -gv 1 -vtv -vp 3.77 .32 1.50 -vd -1.88 2.43 -.29 -vu 0 0 1 -vh 78 -vv 49 -pa 0 -x 960 -y 540 -ps 1 -pj 0 -ab 3 -ad 512 -as 0 -aa .1 -lr 6 -lw .0001 -dt 0 -dc 1 -dj 0 -u- "%dest%\studio.oct" >"%dest%\studio.hdr" 2>"%dest%\gpu.log"
if errorlevel 1 goto :poperr
"%base%bin\ra_bmp.exe" -e auto "%dest%\studio.hdr" "%dest%\preview.bmp" 2>"%dest%\preview.log"
if errorlevel 1 goto :poperr
popd
echo Done. Linear HDR, display preview and logs are in
echo "%dest%"
if /i not "%~1"=="--quiet" pause
exit /b 0
:poperr
popd
:err
echo Render failed. See logs in "%dest%".
if /i not "%~1"=="--quiet" pause
exit /b 1
:unbuilt
echo Run this file from a complete portable build. See README.md.
if /i not "%~1"=="--quiet" pause
exit /b 2
:unwritable
echo Extract the portable build to a writable folder.
if /i not "%~1"=="--quiet" pause
exit /b 2
