@echo off
setlocal
cd /d "%~dp0"

rem CSR BlueSuite etc. set TCL_LIBRARY and break PyInstaller's Tk probe + frozen app.
set "TCL_LIBRARY="
set "TK_LIBRARY="

where py >nul 2>&1 && set "PY=py -3" || set "PY=python"

%PY% -m pip install "pyinstaller>=6.0"
if errorlevel 1 exit /b 1

%PY% -m PyInstaller --noconfirm --clean --windowed --onefile --name GamePadMacroEditor --collect-all tkinter editor.py
if errorlevel 1 exit /b 1

rem Seed sample macros only when missing — never overwrite user-edited files in dist.
set "DST=dist\sd\wiiu\gamepad_macro"
set "SRC=..\sd\wiiu\gamepad_macro"
if not exist "%DST%" mkdir "%DST%"
if not exist "%SRC%\" (
  echo Warning: sample macro folder "%SRC%" not found; nothing seeded.
) else (
  rem FOR /F + dir /b avoids the FOR wildcard gotcha (literal "*" when no file matches).
  for /f "delims=" %%F in ('dir /b /a-d "%SRC%\*" 2^>nul') do (
    if not exist "%DST%\%%F" copy /Y "%SRC%\%%F" "%DST%\" >nul
  )
)

echo.
echo Done: dist\GamePadMacroEditor.exe
echo Macro folder: %DST%
echo   (repo samples are copied only for files that do not exist yet; existing macros are kept.)
echo Copy dist\sd next to the exe if you move the executable alone.
endlocal
