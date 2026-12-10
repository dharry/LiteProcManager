@echo off
setlocal
cd /d "%~dp0" || exit /b 1

set "VSROOT="
for /f "usebackq delims=" %%V in (`^""%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -version "[18.0,19.0)" -requires Microsoft.VisualStudio.Component.VC.ASAN -property installationPath^"`) do set "VSROOT=%%V"
if not defined VSROOT (
    echo Visual Studio 2026 with C++ AddressSanitizer is required.
    exit /b 1
)
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 || exit /b 1
msbuild LiteProcManager.slnx /m /nologo /verbosity:minimal /p:Configuration=ASan /p:Platform=x64 || exit /b 1

set "ASAN_SAVE_DUMPS=%CD%\bin\ASan\unit-asan.dmp"
vstest.console.exe "bin\ASan\LiteProcManagerTests.dll" /Platform:x64 /ResultsDirectory:"bin\ASan\TestResults" /Logger:trx -- RunConfiguration.TreatNoTestsAsError=true
exit /b %errorlevel%
