# SPDX-License-Identifier: GPL-2.0-or-later
# Builds Windows release binary, Inno Setup GUI Installer (Setup.exe), and portable .zip.
param(
    [string]$Version = "1.2.0"
)
$ErrorActionPreference = "Stop"
if ($PSVersionTable.PSVersion.Major -ge 7) {
    $PSNativeCommandUseErrorActionPreference = $true
}

$RepoRoot = Resolve-Path "$PSScriptRoot\..\..\.."
$DistDir = Join-Path $RepoRoot "native\dist"
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

Write-Host "==> Building Windows x64 release binary..."
cargo build --manifest-path (Join-Path $RepoRoot "native\Cargo.toml") --release
if ($LASTEXITCODE -ne 0) {
    throw "cargo build failed with exit code $LASTEXITCODE"
}

$BinPath = Join-Path $RepoRoot "native\target\release\terra-nova.exe"
if (-not (Test-Path $BinPath)) {
    throw "Missing binary $BinPath"
}

Write-Host "==> Creating portable Windows .zip..."
$ZipStage = Join-Path $DistDir "win_portable"
Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $ZipStage
New-Item -ItemType Directory -Force -Path $ZipStage | Out-Null
Copy-Item $BinPath $ZipStage
Copy-Item (Join-Path $RepoRoot "LICENSE") $ZipStage
Copy-Item (Join-Path $RepoRoot "THIRD_PARTY_NOTICES.md") $ZipStage
Copy-Item (Join-Path $RepoRoot "host\ghub_terra_nova_bridge.lua") $ZipStage
Copy-Item (Join-Path $RepoRoot "host\gamestate_integration_terranova.cfg") $ZipStage

$ZipOut = Join-Path $DistDir "TerraNova-v$Version-windows-x64.zip"
Remove-Item -Force -ErrorAction SilentlyContinue $ZipOut
Compress-Archive -Path "$ZipStage\*" -DestinationPath $ZipOut
Remove-Item -Recurse -Force $ZipStage

Write-Host "==> Building Windows Inno Setup installer (Setup.exe)..."
$Iscc = (Get-Command iscc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
if (-not $Iscc) {
    foreach ($Candidate in @(
        "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
        "C:\Program Files\Inno Setup 6\ISCC.exe"
    )) {
        if (Test-Path $Candidate) { $Iscc = $Candidate; break }
    }
}
if (-not $Iscc) {
    throw "Inno Setup compiler (ISCC.exe) not found!"
}
& $Iscc "/DMyAppVersion=$Version" (Join-Path $PSScriptRoot "terra_nova_setup.iss")
if ($LASTEXITCODE -ne 0) {
    throw "ISCC.exe failed with exit code $LASTEXITCODE"
}

$SetupOut = Join-Path $DistDir "TerraNova-v$Version-windows-x64-Setup.exe"
if (-not (Test-Path $SetupOut)) {
    throw "Missing expected installer $SetupOut"
}
Get-ChildItem $DistDir -Filter "TerraNova-v$Version-windows-x64*" | Format-Table Name, Length
