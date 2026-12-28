@echo off
setlocal DisableDelayedExpansion
if "%~1"=="" (
  start "" "%~dp0bin\AcceleradRT.exe" "%~dp0examples\studio.rif"
) else (
  start "" "%~dp0bin\AcceleradRT.exe" "%~f1"
)
endlocal
