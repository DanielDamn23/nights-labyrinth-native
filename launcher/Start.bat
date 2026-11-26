@echo off
rem Night's Labyrinth: starts ELDEN RING NIGHTREIGN with the mod through ME3.
rem Before every start system\Setup-NightsLabyrinth.ps1 checks the folder:
rem  - after an update it removes old files from .\mod that the new version no longer has,
rem  - on the first start (or with -Setup) it copies your own Seamless Co-op
rem    into .\system\SeamlessCoop, sets its save extension to nlab and prepares the mod save.
setlocal
set "ROOT=%~dp0"
set "MODE="
if /i "%~1"=="-Setup" set "MODE=-Setup"

powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%system\Setup-NightsLabyrinth.ps1" -FromStart %MODE%
if errorlevel 2 (
  echo.
  echo Setup finished with warnings ^(see above^).
  echo Press any key to start the game anyway, or close this window.
  pause >nul
) else if errorlevel 1 (
  echo.
  echo Setup could not finish ^(see above^). The game was not started.
  pause
  exit /b 1
)

set "ME3=me3"
where me3 >nul 2>nul || set "ME3=%LOCALAPPDATA%\Programs\garyttierney\me3\bin\me3.exe"
if not "%ME3%"=="me3" if not exist "%ME3%" (
  echo ME3 was not found. Install it from https://me3.help/ and try again.
  pause
  exit /b 1
)
echo Starting ELDEN RING NIGHTREIGN with Night's Labyrinth ...
"%ME3%" launch --auto-detect -p "%ROOT%system\nights-labyrinth.me3"
if errorlevel 1 (
  echo ME3 reported an error ^(see above^).
  pause
)
