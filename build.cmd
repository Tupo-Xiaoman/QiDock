@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
if "%1"=="media-test" (
  if not exist build\media-check mkdir build\media-check
  cl /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /W4 /DUNICODE /D_UNICODE /Fobuild\media-check\ /Febuild\media-check\media_test.exe tests\media_test.cpp /link user32.lib ole32.lib shcore.lib uuid.lib windowscodecs.lib windowsapp.lib || exit /b 1
  build\media-check\media_test.exe
  if errorlevel 1 exit /b 1
  if not errorlevel 0 exit /b 1
  exit /b 0
)
if "%1"=="preview-test" (
  if not exist build\preview-check mkdir build\preview-check
  cl /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /MP3 /W4 /DUNICODE /D_UNICODE /Fobuild\preview-check\ /Febuild\preview-check\preview_test.exe tests\preview_test.cpp src\glass.cpp src\icons.cpp src\art.cpp src\apps.cpp /link /MANIFEST:EMBED /MANIFESTINPUT:src\app.manifest user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib version.lib dwmapi.lib shcore.lib d3d11.lib propsys.lib uuid.lib CoreMessaging.lib dxguid.lib windowscodecs.lib gdiplus.lib windowsapp.lib comctl32.lib imm32.lib || exit /b 1
  build\preview-check\preview_test.exe
  if errorlevel 1 exit /b 1
  if not errorlevel 0 exit /b 1
  exit /b 0
)
if "%1"=="panels-test" (
  if not exist build\panels-check mkdir build\panels-check
  cl /nologo /utf-8 /std:c++20 /EHsc /MT /MP3 /W4 /DUNICODE /D_UNICODE /Fobuild\panels-check\ /Febuild\panels-check\panels_test.exe tests\panels_test.cpp src\glass.cpp src\icons.cpp src\art.cpp /link /MANIFEST:EMBED /MANIFESTINPUT:src\app.manifest user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib version.lib dwmapi.lib shcore.lib d3d11.lib propsys.lib uuid.lib CoreMessaging.lib dxguid.lib windowscodecs.lib gdiplus.lib windowsapp.lib comctl32.lib imm32.lib || exit /b 1
  build\panels-check\panels_test.exe
  if errorlevel 1 exit /b 1
  if not errorlevel 0 exit /b 1
  exit /b 0
)
if "%1"=="surface-test" (
  if not exist build\desktop-check mkdir build\desktop-check
  cl /nologo /utf-8 /std:c++20 /EHsc /MT /MP3 /W4 /DUNICODE /D_UNICODE /Fobuild\desktop-check\ /Febuild\desktop-check\surface_test.exe tests\surface_test.cpp src\config.cpp src\apps.cpp src\art.cpp src\displays.cpp src\faces.cpp src\glass.cpp src\icons.cpp src\island.cpp src\perf.cpp src\sound.cpp src\spectrum.cpp /link user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib version.lib dwmapi.lib shcore.lib d3d11.lib propsys.lib uuid.lib CoreMessaging.lib dxguid.lib windowscodecs.lib gdiplus.lib windowsapp.lib comctl32.lib iphlpapi.lib imm32.lib || exit /b 1
  pushd build\desktop-check
  surface_test.exe
  if errorlevel 1 exit /b 1
  if not errorlevel 0 exit /b 1
  popd
  exit /b 0
)
if "%1"=="test" (
  cl /nologo /utf-8 /std:c++20 /EHsc /W4 /Fobuild\ /Febuild\logic_test.exe tests\logic_test.cpp >build\test.log || (type build\test.log & exit /b 1)
  build\logic_test.exe || exit /b 1
  cl /nologo /utf-8 /std:c++20 /EHsc /W4 /DUNICODE /D_UNICODE /Fobuild\ /Febuild\config_test.exe tests\config_test.cpp src\config.cpp /link ole32.lib windowsapp.lib >>build\test.log || (type build\test.log & exit /b 1)
  build\config_test.exe || exit /b 1
  cl /nologo /utf-8 /std:c++20 /EHsc /W4 /DUNICODE /D_UNICODE /Fobuild\ /Febuild\helper_test.exe tests\helper_test.cpp /link windowsapp.lib >>build\test.log || (type build\test.log & exit /b 1)
  build\helper_test.exe || exit /b 1
  cl /nologo /utf-8 /std:c++20 /EHsc /W4 /DUNICODE /D_UNICODE /Fobuild\ /Febuild\desktop_test.exe tests\desktop_test.cpp src\desktop.cpp /link windowsapp.lib user32.lib shell32.lib ole32.lib uuid.lib comctl32.lib >>build\test.log || (type build\test.log & exit /b 1)
  build\desktop_test.exe
  if errorlevel 1 exit /b 1
  if not errorlevel 0 exit /b 1
  exit /b 0
)
cl /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /MP3 /W4 /DUNICODE /D_UNICODE /Fobuild\ /Fe"QiDock.exe" src\*.cpp /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /MANIFEST:EMBED /MANIFESTINPUT:src\app.manifest user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib version.lib dwmapi.lib shcore.lib d3d11.lib propsys.lib uuid.lib CoreMessaging.lib dxguid.lib windowscodecs.lib gdiplus.lib windowsapp.lib comctl32.lib iphlpapi.lib imm32.lib
