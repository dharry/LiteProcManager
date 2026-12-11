# Regression test for the installer's EXE/VERSION consistency check.
# Runs ISCC in an isolated output directory:
#   1. matching VERSION  -> succeeds and writes the installer
#   2. mismatched VERSION -> fails and writes no installer
param(
    [string]$Iscc = 'C:\Program Files\Inno Setup 7\ISCC.exe',
    [string]$BinDir = (Join-Path (Split-Path $PSScriptRoot) 'bin\Release')
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$script = Join-Path $root 'installer\installer.iss'
$work = Join-Path ([IO.Path]::GetTempPath()) ('lpm-installer-test-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
$failures = 0

function Invoke-Iscc([string]$name, [string]$version) {
    $out = Join-Path $work $name
    $versionFile = Join-Path $work "$name.VERSION"
    [IO.File]::WriteAllText($versionFile, $version)
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'  # ISCC warnings go to stderr
    $output = & $Iscc "/O$out" "/DVersionFile=$versionFile" "/DAppBinDir=$BinDir" $script 2>&1
    $code = $LASTEXITCODE
    $ErrorActionPreference = $previous
    [pscustomobject]@{
        ExitCode = $code
        Installer = Test-Path (Join-Path $out 'LiteProcManagerSetup.exe')
        Output = ($output | Out-String)
    }
}

try {
    $exeVersion = (Get-Item (Join-Path $BinDir 'LiteProcManager.exe')).VersionInfo.FileVersion
    if ($exeVersion -notmatch '^(\d+\.\d+\.\d+)\.0$') { throw "Unexpected EXE file version: $exeVersion" }
    $matching = $Matches[1]

    $ok = Invoke-Iscc 'match' $matching
    if ($ok.ExitCode -ne 0 -or -not $ok.Installer) {
        Write-Host "FAIL: matching version ($matching) must build an installer"; Write-Host $ok.Output; $failures++
    } else { Write-Host "PASS: matching version ($matching) builds an installer" }

    $bad = Invoke-Iscc 'mismatch' '0.0.1'
    if ($bad.ExitCode -eq 0 -or $bad.Installer) {
        Write-Host 'FAIL: mismatched version must fail and write no installer'; Write-Host $bad.Output; $failures++
    } else { Write-Host 'PASS: mismatched version fails and writes no installer' }
}
finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
exit $failures
