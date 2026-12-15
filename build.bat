@echo off
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novswhere

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"

if "%VSINSTALL%"=="" (
    echo Visual Studio VC tools bulunamadi.
    exit /b 1
)

set "MODE=%~1"
if "%MODE%"=="" set "MODE=x64"

if /i "%MODE%"=="x64" goto :do_x64
if /i "%MODE%"=="x86" goto :do_x86
if /i "%MODE%"=="release" goto :do_release

echo Kullanim: build.bat [x64 ^| x86 ^| release]
exit /b 1

:do_x64
call :build_arch x64 "bin" "bin\watsup.exe"
exit /b %ERRORLEVEL%

:do_x86
call :build_arch x86 "bin\x86" "bin\x86\watsup.exe"
exit /b %ERRORLEVEL%

:do_release
call :build_arch x64 "bin\x64" "bin\x64\watsup.exe"
if errorlevel 1 exit /b 1

call :build_arch x86 "bin\x86" "bin\x86\watsup.exe"
if errorlevel 1 exit /b 1

copy /y "bin\x64\watsup.exe" "bin\watsup.exe" >nul 2>nul

if exist dist rmdir /s /q dist
mkdir dist
mkdir dist\pkg-x64
mkdir dist\pkg-x86

copy /y "bin\x64\watsup.exe" "dist\watsup-win-x64.exe" >nul
copy /y "bin\x86\watsup.exe" "dist\watsup-win-x86.exe" >nul

copy /y "bin\x64\watsup.exe" "dist\pkg-x64\watsup.exe" >nul
copy /y "README.md" "dist\pkg-x64\README.md" >nul
copy /y "bin\x86\watsup.exe" "dist\pkg-x86\watsup.exe" >nul
copy /y "README.md" "dist\pkg-x86\README.md" >nul

powershell -NoProfile -Command "Compress-Archive -Path 'dist\pkg-x64\*' -DestinationPath 'dist\watsup-win-x64.zip' -Force; Compress-Archive -Path 'dist\pkg-x86\*' -DestinationPath 'dist\watsup-win-x86.zip' -Force; $lines = Get-ChildItem 'dist\watsup-win-*' -File | Sort-Object Name | ForEach-Object { $h = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(); $h + '  ' + $_.Name }; Set-Content -Path 'dist\SHA256SUMS.txt' -Value $lines -Encoding ascii"
if errorlevel 1 exit /b 1

rmdir /s /q dist\pkg-x64
rmdir /s /q dist\pkg-x86

echo Release paketleri hazir: dist\
exit /b 0

:build_arch
setlocal
set "ARCH=%~1"
set "OUTDIR=%~2"
set "OUTEXE=%~3"

echo [%ARCH%] Derleniyor -^> %OUTEXE%
call "%VSINSTALL%\VC\Auxiliary\Build\vcvarsall.bat" %ARCH% >nul
if errorlevel 1 (
    echo vcvarsall.bat %ARCH% basarisiz oldu.
    endlocal & exit /b 1
)

if not exist "%OUTDIR%" mkdir "%OUTDIR%"

rc /nologo /fo "%OUTDIR%\watsup.res" src\watsup.rc
if errorlevel 1 (
    endlocal & exit /b 1
)

cl /nologo /std:c++17 /O1 /MT /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\*.cpp /Fo"%OUTDIR%\\" /Fe:"%OUTEXE%" /link /SUBSYSTEM:WINDOWS "%OUTDIR%\watsup.res" user32.lib shell32.lib gdi32.lib gdiplus.lib advapi32.lib ole32.lib propsys.lib
if errorlevel 1 (
    endlocal & exit /b 1
)

endlocal & exit /b 0

:novswhere
echo vswhere.exe bulunamadi: "%VSWHERE%"
exit /b 1
