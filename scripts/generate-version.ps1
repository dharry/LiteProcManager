param([Parameter(Mandatory)][string]$OutputDirectory)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$version = [IO.File]::ReadAllText((Join-Path $root 'VERSION')).Trim()
if ($version -notmatch '^(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})$') {
    throw 'VERSION must contain major.minor.patch using decimal integers.'
}
$major, $minor, $patch = $version.Split('.')
if ([int]$major -gt 65535 -or [int]$minor -gt 65535 -or [int]$patch -gt 65535) {
    throw 'Each VERSION component must fit in a Windows version field (0-65535).'
}

$header = @"
#pragma once
#define APP_VERSION_MAJOR $major
#define APP_VERSION_MINOR $minor
#define APP_VERSION_PATCH $patch
#define APP_VERSION_STR L"$version"
#define APP_VERSION_ANSI "$version"
"@
$manifest = [IO.File]::ReadAllText((Join-Path $root 'src/resource.manifest.in'))
[IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'lite_proc_manager_version.h'), $header + [Environment]::NewLine)
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'resource.manifest'), $manifest.Replace('@APP_VERSION@', $version))
