@echo off
setlocal
cd /d "%~dp0"

if not exist "C:\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
  echo [x] MSVC not found
  exit /b 1
)
call "C:\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul

set QMAKE=F:\Qt\6.8.3\msvc2022_64\bin\qmake.exe
if not exist "%QMAKE%" (
  echo [x] qmake not found
  exit /b 1
)

"%QMAKE%" v5.pro || exit /b 1

rem inject /Zi + /DEBUG so release build keeps a PDB (crash stacks stay symbolizable)
powershell -NoProfile -ExecutionPolicy Bypass -Command "Get-ChildItem 'Makefile*' | ForEach-Object { $c = Get-Content $_.FullName -Raw; $c = $c -replace '(?m)^CXXFLAGS      = ', 'CXXFLAGS      = /Zi '; $c = $c -replace '/INCREMENTAL:NO', '/INCREMENTAL:NO /DEBUG'; Set-Content $_.FullName $c -NoNewline }"

nmake || exit /b 1

echo.
echo [ok] %~dp0build\ScrcpyNative.exe
