<#
Collects a finished build into the two things that get released:

    dist\CadThumbs-<version>-portable.zip
    dist\CadThumbs-<version>-setup.exe      (needs Inno Setup 6)

    .\scripts\package.ps1 -BuildDir build
#>
param(
    [string]$BuildDir = "build",
    [string]$OutDir = "dist",
    [string]$InnoSetup = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path (Resolve-Path $BuildDir).Path "bin"
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

$header = Get-Content (Join-Path $root "src\version.h") -Raw
if ($header -notmatch 'CADTHUMBS_VERSION_STRING\s+"([^"]+)"') { throw "no version in src\version.h" }
$version = $Matches[1]

$stage = Join-Path $OutDir "CadThumbs"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $stage "licenses") | Out-Null

Copy-Item (Join-Path $bin "cadthumbs.dll"), (Join-Path $bin "CadThumbs.exe") $stage
Copy-Item (Join-Path $root "LICENSE") (Join-Path $stage "LICENSE.txt")
Copy-Item (Join-Path $root "THIRD-PARTY-NOTICES.md") (Join-Path $stage "THIRD-PARTY-NOTICES.txt")
Copy-Item (Join-Path $root "licenses\*") (Join-Path $stage "licenses")

# --- installer (before the portable readme is added to the folder)
if (-not $InnoSetup) {
    $candidates = @(
        (Get-Command iscc.exe -ErrorAction SilentlyContinue | ForEach-Object Source),
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
    )
    $InnoSetup = $candidates | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
}
if ($InnoSetup) {
    & $InnoSetup /Qp "/DAppVersion=$version" "/DSourceDir=$stage" "/DOutputDir=$OutDir" (Join-Path $root "installer\cadthumbs.iss")
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed" }
} else {
    Write-Warning "Inno Setup 6 not found, skipping the installer (pass -InnoSetup <path to ISCC.exe>)"
}

# --- portable zip
Copy-Item (Join-Path $root "installer\portable-readme.txt") (Join-Path $stage "README.txt")
$zip = Join-Path $OutDir "CadThumbs-$version-portable.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal

Get-ChildItem $OutDir -File | ForEach-Object { "{0,-40} {1,8:N1} MB" -f $_.Name, ($_.Length / 1MB) }
