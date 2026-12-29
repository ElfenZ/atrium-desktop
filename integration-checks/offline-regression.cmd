@echo off
setlocal
set "VS2022=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
call "%VS2022%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
set "DOTNET_GENERATE_ASPNET_CERTIFICATE=false"
set "DOTNET_CLI_TELEMETRY_OPTOUT=1"
set "NuGetAudit=false"
set "RestoreSources=%~dp0nuget-empty"
set "repo=%~dp0..\atrium-desktop"
set "build=%repo%\native\build\development"
set "syslibs=windowsapp.lib d3d11.lib dxgi.lib dxguid.lib dcomp.lib d2d1.lib dwrite.lib shcore.lib user32.lib gdi32.lib shell32.lib ole32.lib dwmapi.lib version.lib propsys.lib shlwapi.lib xmllite.lib oleaut32.lib uuid.lib imm32.lib powrprof.lib wlanapi.lib windowscodecs.lib winhttp.lib setupapi.lib taskschd.lib iphlpapi.lib pdh.lib advapi32.lib comctl32.lib icu.lib wbemuuid.lib secur32.lib winsqlite3.lib bcrypt.lib dxva2.lib wtsapi32.lib"
set "cxx=/nologo /std:c++20 /EHsc /MT /utf-8 /W4 /WX /permissive- /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DATRIUM_DEVELOPMENT"
cd /d "%~dp0" || exit /b 1
python prepare-offline.py || exit /b 1
if /i "%~1"=="--tray-settings" goto tray_settings
call :native notification-stability "%repo%\native\tests\notification_stability.cpp" || exit /b 1
notification-stability.exe || exit /b 1
:tray_settings
call :native tray-regression tray-regression.cpp || exit /b 1
tray-regression.exe || exit /b 1
call :native settings-normalizer settings-normalizer.cpp || exit /b 1
mkdir "%~dp0tmp" 2>nul
set "TEMP=%~dp0tmp"
set "TMP=%TEMP%"
dotnet run --project "%repo%\tests\SettingsChecks\SettingsChecks.csproj" -c Release --no-restore -- --core-normalizer "%~dp0settings-normalizer.exe" --repo-root "%repo%"
exit /b %errorlevel%
:native
cl.exe %cxx% /I"%repo%\native\core" /I"%repo%\native\indexer" /Fo"%~1.obj" /Fe"%~1.exe" "%~2" "%build%\core\atrium_core_lib.lib" "%build%\indexer\atrium_index.lib" %syslibs% /link /OPT:REF
exit /b %errorlevel%
