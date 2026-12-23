@echo off
rem Double-click to start TandyShellGUI in DOSBox.
cd /d "%~dp0"
set "DB="
for /d %%D in ("%ProgramFiles(x86)%\DOSBox*" "%ProgramFiles%\DOSBox*" "%LocalAppData%\Programs\DOSBox*" "C:\DOSBox*") do if exist "%%~D\dosbox.exe" set "DB=%%~D\dosbox.exe"
if not defined DB (
    echo DOSBox was not found in the usual folders.
    echo Drag tandy.conf onto your DOSBox shortcut, or install DOSBox from
    echo https://www.dosbox.com and try again.
    pause
    exit /b 1
)
rem Stop Windows from stretching the window, which blurs it on scaled screens.
set "__COMPAT_LAYER=HIGHDPIAWARE"
start "" "%DB%" -conf tandy.conf
