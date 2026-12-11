[CmdletBinding()]
param(
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release",

    [switch]$Clean,
    [switch]$Full
)

$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$BuildDirName = if ($Full) { "build-windows-full" } else { "build-windows" }
$BuildDir = Join-Path $Root $BuildDirName

if ($Clean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}

Write-Host "Project: $Root"
Write-Host "Build:   $BuildDir"
Write-Host "Config:  $Configuration"

$CMakeArgs = @(
    "-S", $Root,
    "-B", $BuildDir,
    "-G", "Visual Studio 17 2022",
    "-A", "x64",
    "-DMR18_WINDOWS_FULL=$($Full.IsPresent.ToString().ToLowerInvariant())"
)

cmake @CMakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

cmake --build $BuildDir --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed" }

Write-Host "Build complete. Look for MR18 DAW.exe under $BuildDir"
