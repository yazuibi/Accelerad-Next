@echo off
setlocal DisableDelayedExpansion
echo AcceleradNext - GPU compatibility check
echo This only loads programs and prepares geometry. No rays or analysis tasks.
echo The first check on a new driver may take a few minutes.
set "reportdir=%~dp0diagnostics"
if not exist "%reportdir%\." mkdir "%reportdir%" 2>nul
if not exist "%reportdir%\." set "reportdir=%TEMP%"
:unique
set "result=%reportdir%\AcceleradNext-GPU-%RANDOM%-%RANDOM%.json"
if exist "%result%" goto unique
"%~dp0bin\accelerad_gpu.exe" --check-all > "%result%"
set "rc=%errorlevel%"
if exist "%result%" type "%result%"
echo.
if "%rc%"=="0" (
    echo READY. All detected GPUs passed preparation.
) else (
    echo INCOMPLETE. Check each device and the first reported error.
    echo Check the NVIDIA display driver and extract the entire package.
)
if exist "%result%" echo Report saved in "%result%"
if /i not "%~1"=="--quiet" pause
exit /b %rc%
