@echo off
setlocal
rem DIAG-SGT-925 - copy next to RyGTLauncher.exe and start with this file.
pushd "%~dp0" || exit /b 1
if not exist "RyGTLauncher.exe" (
  echo Copy GT7-Track.cmd next to RyGTLauncher.exe, then run it there.
  pause
  popd
  exit /b 1
)
set "SHADGT_DIAG_TRACK_WINDOWS=1"
echo GT7 Diagnostics only. F6 = open, F7 = stands. Each window lasts 8 seconds.
echo Leave 10 seconds between keys. The file is diag\timestamp\timeline.csv.
start "" ".\RyGTLauncher.exe"
popd
endlocal
