@echo off
setlocal EnableExtensions
set "ROOT=%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"

rem Locate Visual Studio 2026 with its native C++ build tools.
if not exist "%VSWHERE%" (
  echo [ERROR] Visual Studio Installer vswhere.exe was not found:
  echo         %VSWHERE%
  echo Install or repair Visual Studio 2026 with the C++ desktop workload.
  pause
  exit /b 1
)

set "VSROOT="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -version "[18.0,19.0)" -products * -requires Microsoft.VisualStudio.Component.VC.CoreBuildTools -property installationPath`) do set "VSROOT=%%I"

if not defined VSROOT (
  echo [ERROR] Visual Studio 2026 C++ build tools were not found.
  echo Open Visual Studio Installer and add the workload:
  echo   Desktop development with C++
  pause
  exit /b 1
)

set "VSDEVCMD=%VSROOT%\Common7\Tools\VsDevCmd.bat"
if not exist "%VSDEVCMD%" (
  echo [ERROR] VsDevCmd.bat was not found in:
  echo         %VSROOT%
  pause
  exit /b 1
)

rem Initialize the MSVC/Windows SDK environment used by clang-cl for headers and libraries.
call "%VSDEVCMD%" -no_logo -arch=amd64 -host_arch=amd64
if errorlevel 1 goto failed

if not defined WindowsSdkDir (
  echo [ERROR] Windows SDK environment is missing.
  echo Install a Windows 10 or Windows 11 SDK in Visual Studio Installer.
  pause
  exit /b 1
)

set "CLANG_CL=%VCINSTALLDIR%Tools\Llvm\bin\clang-cl.exe"
if not exist "%CLANG_CL%" set "CLANG_CL=%VCINSTALLDIR%Tools\Llvm\x64\bin\clang-cl.exe"
if not exist "%CLANG_CL%" (
  echo [ERROR] clang-cl.exe was not found in this VS 2026 installation.
  echo In Visual Studio Installer add:
  echo   C++ Clang Compiler for Windows
  pause
  exit /b 1
)

where cmake >nul 2>nul
if errorlevel 1 (
  set "CMAKE_BIN=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
  if exist "%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
)
where cmake >nul 2>nul
if errorlevel 1 (
  echo [ERROR] CMake was not found. Install C++ CMake tools for Windows or add CMake to PATH.
  pause
  exit /b 1
)

where ninja >nul 2>nul
if errorlevel 1 (
  if exist "%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe" set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
)
where ninja >nul 2>nul
if errorlevel 1 (
  echo [ERROR] Ninja was not found. Install C++ CMake tools for Windows in Visual Studio Installer.
  pause
  exit /b 1
)

echo.
echo Building XP Mini Player with:
echo   Visual Studio: %VSROOT%
echo   Compiler:      %CLANG_CL%
echo   Windows SDK:   %WindowsSdkDir%
echo.

cmake -S "%ROOT%" -B "%ROOT%build-vs2026-clang" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="%CLANG_CL%" -DCMAKE_CXX_COMPILER="%CLANG_CL%" -DXPPLAYER_BUILD_TESTS=ON
if errorlevel 1 goto failed

cmake --build "%ROOT%build-vs2026-clang" --parallel
if errorlevel 1 goto failed

ctest --test-dir "%ROOT%build-vs2026-clang" --output-on-failure --no-tests=error
if errorlevel 1 goto failed

if not exist "%ROOT%build-vs2026-clang\XP Mini Player.exe" (
  echo [ERROR] Build finished but the executable was not found.
  goto failed
)

echo.
echo Build complete:
echo %ROOT%build-vs2026-clang\XP Mini Player.exe
echo.
echo Keep the generated assets folder beside the executable.
echo It contains the no-track cover and optional icon overrides.
echo.
pause
exit /b 0

:failed
echo.
echo Build failed. Review the first CMake, compiler, or linker error above.
pause
exit /b 1
