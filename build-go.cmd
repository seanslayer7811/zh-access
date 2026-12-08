@echo off
rem Builds Generals Online (GeneralsOnlineZH.exe) from gosrc with the accessibility changes.
rem Same preset as Generals Online's own build server: win32-vcpkg (x86-windows-static-md).
rem vcpkg lives in %TEMP%\zv\vcpkg (bootstrap it first); the build goes to %TEMP%\gob.
rem The source folder path is too long for MSVC, so it is mapped to W: with subst.
setlocal
set ROOT=%~dp0
if not exist W:\build.cmd subst W: "%ROOT:~0,-1%" || exit /b 1
set PATH=W:\tools\mingit\cmd;%PATH%
set GIT_CONFIG_COUNT=1
set GIT_CONFIG_KEY_0=core.longpaths
set GIT_CONFIG_VALUE_0=true
set VCPKG_ROOT=%TEMP%\zv\vcpkg
set VCPKG_DEFAULT_BINARY_CACHE=%TEMP%\zv\cache
if not exist "%VCPKG_DEFAULT_BINARY_CACHE%" mkdir "%VCPKG_DEFAULT_BINARY_CACHE%"
set VCPKG_DOWNLOADS=%TEMP%\zv\dl
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul
where cl >nul || exit /b 1
cd /d W:\gosrc || exit /b 1
if not exist %TEMP%\gob\CMakeCache.txt (
  cmake --preset win32-vcpkg -B %TEMP%\gob -DRTS_BUILD_GENERALS=OFF -DRTS_BUILD_CORE_TOOLS=OFF -DRTS_BUILD_ZEROHOUR_TOOLS=OFF "-DVCPKG_INSTALL_OPTIONS=--x-buildtrees-root=%TEMP%\zv\bt" || exit /b 1
)
cmake --build %TEMP%\gob --config Release --target z_generals || exit /b 1
echo BUILD OK
