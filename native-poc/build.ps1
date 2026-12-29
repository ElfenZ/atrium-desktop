# Builds the offline POC against the Atrium static core library with MSVC (VS2022 BuildTools),
# the same toolchain the core was built with (Release, /MT, C++20).
#
#   powershell -ExecutionPolicy Bypass -File build.ps1            # build
#   powershell -ExecutionPolicy Bypass -File build.ps1 -Run       # build, then run
#   powershell -ExecutionPolicy Bypass -File build.ps1 -Run -Log  # ... and show the production log
param(
    [switch]$Run,
    [switch]$Log
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Split-Path -Parent $root
$core = Join-Path $repo 'atrium-desktop\native\core'
$libDir = Join-Path $repo 'atrium-desktop\native\build\win-x64'
$coreLib = Join-Path $libDir 'core\atrium_core_lib.lib'
$indexLib = Join-Path $libDir 'indexer\atrium_index.lib'
$out = Join-Path $root 'build'
$exe = Join-Path $out 'poc.exe'

foreach ($needed in @($coreLib, $indexLib)) {
    if (-not (Test-Path $needed)) {
        throw "missing build artifact: $needed (build Atrium's native core first)"
    }
}

$vcvarsCandidates = @(
    'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
)
$vcvars = $vcvarsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $vcvars) { throw 'vcvars64.bat not found: no Visual Studio 2022 C++ toolset installed' }

New-Item -ItemType Directory -Force -Path $out | Out-Null

$sources = @(
    'src\harness.cpp',
    'src\wpn_store.cpp',
    'src\listener_snapshot.cpp',
    'src\source_filter.cpp',
    'src\banner_chrome.cpp',
    'src\ui_block.cpp',
    'src\main.cpp'
)

# /utf-8 /DUNICODE /D_UNICODE as native/tests/CMakeLists.txt; NOMINMAX WIN32_LEAN_AND_MEAN as the
# core target's PUBLIC definitions; /MT because atrium_core_lib.lib was built with the static CRT.
$cxxFlags = @(
    '/nologo', '/std:c++20', '/EHsc', '/MT', '/O2', '/Ob2', '/DNDEBUG', '/W4', '/permissive-',
    '/utf-8', '/DUNICODE', '/D_UNICODE', '/DWIN32', '/D_WINDOWS', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN',
    '/DWINVER=0x0A00', '/D_WIN32_WINNT=0x0A00'
)
$includes = @("/I`"$core`"", '/Isrc')
$quotedSources = $sources | ForEach-Object { "`"$_`"" }

# The same import libraries Atrium.exe links (native/build/win-x64/build.ninja), so any production object
# the POC pulls in resolves exactly as in the app.
$libs = @(
    "`"$coreLib`"", "`"$indexLib`"",
    'userenv.lib', 'psapi.lib', 'cfgmgr32.lib', 'windowsapp.lib', 'd3d11.lib', 'dxgi.lib', 'dxguid.lib',
    'dcomp.lib', 'd2d1.lib', 'dwrite.lib', 'shcore.lib', 'user32.lib', 'gdi32.lib', 'shell32.lib',
    'ole32.lib', 'dwmapi.lib', 'version.lib', 'propsys.lib', 'shlwapi.lib', 'xmllite.lib', 'oleaut32.lib',
    'uuid.lib', 'imm32.lib', 'powrprof.lib', 'wlanapi.lib', 'windowscodecs.lib', 'winhttp.lib',
    'setupapi.lib', 'taskschd.lib', 'iphlpapi.lib', 'pdh.lib', 'advapi32.lib', 'comctl32.lib', 'icu.lib',
    'wbemuuid.lib', 'secur32.lib', 'winsqlite3.lib', 'bcrypt.lib', 'dxva2.lib', 'wtsapi32.lib',
    'kernel32.lib', 'gdi32.lib', 'winspool.lib', 'comdlg32.lib'
)

$cmdFile = Join-Path $out 'build-poc.cmd'
$lines = @(
    '@echo off',
    "call `"$vcvars`" 1>nul 2>nul || exit /b 1",
    "pushd `"$root`"",
    "cl $($cxxFlags -join ' ') $($includes -join ' ') $($quotedSources -join ' ') /Fe:`"$exe`" /Fd:`"$out\poc.pdb`" /Fo:`"$out\\`" /link /MACHINE:X64 /SUBSYSTEM:CONSOLE /INCREMENTAL:NO $($libs -join ' ')",
    'set RC=%ERRORLEVEL%',
    'popd',
    'exit /b %RC%'
)
Set-Content -Path $cmdFile -Value $lines -Encoding ASCII

Write-Host "vcvars: $vcvars"
Write-Host "core lib: $coreLib"
& cmd.exe /c "`"$cmdFile`""
$rc = $LASTEXITCODE
if ($rc -ne 0) { throw "cl.exe failed with exit code $rc" }
if (-not (Test-Path $exe)) { throw "cl.exe reported success but $exe is missing" }

Write-Host "`nbuilt: $exe"

if ($Run) {
    # The only data directory the POC accepts: its own, under native-poc. main.cpp refuses anything else
    # before production DataDirectory() (which creates the folder) runs.
    $runtime = Join-Path $root 'data\runtime'
    New-Item -ItemType Directory -Force -Path $runtime | Out-Null
    & $exe --development --data-dir $runtime
    $runRc = $LASTEXITCODE
    if ($Log) {
        $coreLog = Join-Path $runtime 'logs\core.log'
        if (Test-Path $coreLog) {
            Write-Host "`n--- production log lines ($coreLog) ---"
            Get-Content $coreLog -Tail 40
        }
    }
    exit $runRc
}
