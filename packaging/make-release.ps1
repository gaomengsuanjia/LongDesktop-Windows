# Build the portable zip + SHA256 from the local Release build.
# Usage: powershell -ExecutionPolicy Bypass -File packaging\make-release.ps1
# No network, no registry, no elevation. The staging directory is created in
# TEMP by this script and removed only after the archive is written.
param([string]$BuildDir = "build")
$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$Exe = Join-Path (Join-Path $Root $BuildDir) "app\Release\LongDesktop.exe"
if (-not (Test-Path $Exe)) { throw "Release exe not found: $Exe" }

$Version = (Get-Item $Exe).VersionInfo.ProductVersion
if (-not $Version) { throw "No version resource in $Exe" }
$Name = "LongDesktop-$Version-win-x64"

$Dist = Join-Path $Root "dist"
if (-not (Test-Path $Dist)) { New-Item -ItemType Directory -Path $Dist | Out-Null }

$Stage = Join-Path $env:TEMP ("ld-release-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $Stage | Out-Null

try {
    Copy-Item $Exe (Join-Path $Stage "LongDesktop.exe")
    Copy-Item (Join-Path $Root "README.md") $Stage
    Copy-Item (Join-Path $Root "LICENSE") $Stage
    foreach ($File in "install.cmd", "restore.cmd", "uninstall.cmd") {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot "bundle\$File") -Destination $Stage
    }

    $Zip = Join-Path $Dist "$Name.zip"
    if (Test-Path $Zip) { Remove-Item $Zip -Force }
    Compress-Archive -Path (Join-Path $Stage "*") -DestinationPath $Zip `
        -CompressionLevel Optimal

    $Hash = (Get-FileHash $Zip -Algorithm SHA256).Hash.ToLowerInvariant()
    [System.IO.File]::WriteAllText(
        "$Zip.sha256",
        "$Hash  $Name.zip`n",
        (New-Object System.Text.UTF8Encoding($false)))

    Write-Host "Package: $Zip"
    Write-Host "SHA256:  $Hash"
    Write-Host "Size:    $((Get-Item $Zip).Length) bytes"
    Write-Host "Contents:"
    Get-ChildItem (Join-Path $Stage "*") |
        ForEach-Object { Write-Host "  $($_.Name)" }
}
finally {
    if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
}
