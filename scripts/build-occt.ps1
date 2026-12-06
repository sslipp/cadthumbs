<#
Downloads Open CASCADE Technology and builds the static libraries CadThumbs
links against: just the STEP / IGES translators and the mesher, no
visualisation, no Draw, no optional third-party libraries.

    .\scripts\build-occt.ps1 -WorkDir D:\occt -Jobs 4

Needs cmake, ninja and a MinGW-w64 gcc on PATH. The result ends up in
<WorkDir>\install; pass that folder to CMake as OpenCASCADE_DIR or
CMAKE_PREFIX_PATH when configuring CadThumbs.

It is a big build (about 4000 files). Each compiler process can take more
than a gigabyte of memory, so keep -Jobs low on a machine with little RAM.
#>
param(
    [Parameter(Mandatory = $true)][string]$WorkDir,
    [string]$Version = "8_0_2",
    [int]$Jobs = 4
)

$ErrorActionPreference = "Stop"

New-Item -ItemType Directory -Force $WorkDir | Out-Null
$WorkDir = (Resolve-Path $WorkDir).Path
$archive = Join-Path $WorkDir "occt-$Version.tar.gz"
$source = Join-Path $WorkDir "OCCT-$Version"
$build = Join-Path $WorkDir "build"
$install = Join-Path $WorkDir "install"

if (-not (Test-Path $source)) {
    if (-not (Test-Path $archive)) {
        Invoke-WebRequest "https://github.com/Open-Cascade-SAS/OCCT/archive/refs/tags/V$Version.tar.gz" -OutFile $archive
    }
    tar -xf $archive -C $WorkDir
    if ($LASTEXITCODE -ne 0) { throw "could not unpack $archive" }
}

$flags = "-ffunction-sections -fdata-sections"
cmake -S $source -B $build -G Ninja `
    -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ `
    -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" `
    -DBUILD_LIBRARY_TYPE=Static `
    "-DINSTALL_DIR=$($install -replace '\', '/')" `
    -DBUILD_MODULE_ApplicationFramework=OFF `
    -DBUILD_MODULE_DataExchange=OFF `
    -DBUILD_MODULE_DETools=OFF `
    -DBUILD_MODULE_Draw=OFF `
    -DBUILD_MODULE_FoundationClasses=OFF `
    -DBUILD_MODULE_ModelingAlgorithms=OFF `
    -DBUILD_MODULE_ModelingData=OFF `
    -DBUILD_MODULE_Visualization=OFF `
    "-DBUILD_ADDITIONAL_TOOLKITS=TKDESTEP;TKDEIGES;TKMesh" `
    -DUSE_FREETYPE=OFF -DUSE_TK=OFF -DUSE_TBB=OFF `
    -DUSE_OPENGL=OFF -DUSE_GLES2=OFF -DUSE_D3D=OFF `
    -DBUILD_DOC_Overview=OFF -DBUILD_GTEST=OFF -DBUILD_USE_PCH=OFF
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }

cmake --build $build -j $Jobs
if ($LASTEXITCODE -ne 0) { throw "build failed (if the compiler ran out of memory, run again with a smaller -Jobs: it continues where it stopped)" }

cmake --install $build
if ($LASTEXITCODE -ne 0) { throw "install failed" }

Write-Host "OpenCascade is in $install"
