@echo off
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novswhere

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"

if "%VSINSTALL%"=="" (
    echo Visual Studio VC tools bulunamadi.
    exit /b 1
)

call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo vcvars64.bat basarisiz oldu.
    exit /b 1
)

if not exist bin mkdir bin

rc /nologo /fo bin\watsup.res src\watsup.rc
if errorlevel 1 exit /b 1

cl /nologo /std:c++17 /O1 /MT /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\*.cpp /Fobin\ /Fe:bin\watsup.exe /link /SUBSYSTEM:WINDOWS bin\watsup.res user32.lib shell32.lib gdi32.lib gdiplus.lib advapi32.lib ole32.lib propsys.lib
if errorlevel 1 exit /b 1

echo Derleme basarili: bin\watsup.exe
exit /b 0

:novswhere
echo vswhere.exe bulunamadi: "%VSWHERE%"
exit /b 1
