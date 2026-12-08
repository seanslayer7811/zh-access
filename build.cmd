@echo off
rem Builds Zero Hour (generalszh.exe) from gzsrc with the accessibility changes.
rem Uses VS 2022 Build Tools (x86) and the portable MinGit in tools\mingit.
rem Paths here are too long for MSVC and Git, so the source folder is mapped to W:
rem and the build output goes to %BUILD_DIR% (default: a short temp folder), mapped to V:.
setlocal
set ROOT=%~dp0
if "%BUILD_DIR%"=="" set BUILD_DIR=%TEMP%\gzbuild
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"
if not exist W:\build.cmd subst W: "%ROOT:~0,-1%" || exit /b 1
if not exist V:\ subst V: "%BUILD_DIR%" || exit /b 1
set PATH=W:\tools\mingit\cmd;%PATH%
set GIT_CONFIG_COUNT=1
set GIT_CONFIG_KEY_0=core.longpaths
set GIT_CONFIG_VALUE_0=true
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul
where cl >nul || exit /b 1
cd /d W:\gzsrc || exit /b 1
if not exist V:\zh\CMakeCache.txt (
  cmake --preset win32 -B V:\zh -DRTS_BUILD_GENERALS=OFF -DRTS_BUILD_CORE_TOOLS=OFF -DRTS_BUILD_ZEROHOUR_TOOLS=OFF || exit /b 1
)
cmake --build V:\zh --config Release --target z_generals || exit /b 1
echo BUILD OK
