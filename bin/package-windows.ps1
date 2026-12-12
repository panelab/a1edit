# Builds A1Edit with CMake and MSVC and gathers everything it needs to
# run on another Windows machine: Qt (windeployqt), the QML it imports and
# FFmpeg's DLLs and ONNX Runtime (for the AI tools), in dist\A1Edit, zipped
# as A1Edit-<version>-windows-<arch>.zip, and an installer,
# A1Edit-<version>-windows-<arch>-setup.exe, when Inno Setup's iscc is on
# PATH. <arch> is x64, or arm64 when built on (and for) Windows on ARM.
#
#   bin\package-windows.ps1 -FfmpegRoot C:\ffmpeg [-BuildDir build-windows]
#
# Run it from a Developer PowerShell (cl.exe on PATH) with Qt 6's bin folder
# on PATH or -QtRoot set. FfmpegRoot is a shared FFmpeg build with include\,
# lib\ and bin\, such as BtbN's ffmpeg-*-win64-gpl-shared.
param(
    [Parameter(Mandatory = $true)][string]$FfmpegRoot,
    [string]$BuildDir = "build-windows",
    [string]$QtRoot = ""
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Version = (Get-Content "$Root\VERSION" -TotalCount 1).Trim()
# The machine's own: the CI builds each natively, as the compiler from
# the Developer PowerShell does.
$Arch = if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") { "arm64" } else { "x64" }
if ($QtRoot -ne "") { $env:PATH = "$QtRoot\bin;$env:PATH" }
if (-not [System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir = Join-Path $Root $BuildDir }

# An .ico from the SVG when ImageMagick is around; CMake picks it up.
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
if (Get-Command magick -ErrorAction SilentlyContinue) {
    magick -background none "$Root\src\icon.svg" -define icon:auto-resize=256,128,64,48,32,16 "$BuildDir\a1edit.ico"
}

# Vulkan's headers (VULKAN_HEADERS_DIR, set by CI): without them the build
# has no Vulkan check before the interface falls back, and the export can't
# use Vulkan on the Vega iGPUs that hang on Direct3D 11.
$configure = @("-S", $Root, "-B", $BuildDir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DA1EDIT_TESTS=OFF", "-DA1EDIT_UPDATES=ON", "-DFFMPEG_ROOT=$FfmpegRoot")
if ($env:VULKAN_HEADERS_DIR) { $configure += "-DVULKAN_HEADERS_DIR=$env:VULKAN_HEADERS_DIR" }
cmake @configure
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }
cmake --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

$Dist = Join-Path $Root "dist\A1Edit"
if (Test-Path $Dist) { Remove-Item -Recurse -Force $Dist }
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
Copy-Item "$BuildDir\a1edit.exe" $Dist

# Qt's DLLs, plugins and the QML modules the app imports.
windeployqt --release --qmldir "$Root\src\qml" --no-translations --compiler-runtime "$Dist\a1edit.exe"
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed" }

# FFmpeg: the libraries the app links, plus ffmpeg.exe and ffprobe.exe,
# which exports, previews, proxies and media scans run.
Copy-Item "$FfmpegRoot\bin\*.dll" $Dist
foreach ($tool in "ffmpeg.exe", "ffprobe.exe") {
    if (Test-Path "$FfmpegRoot\bin\$tool") { Copy-Item "$FfmpegRoot\bin\$tool" $Dist }
}
Copy-Item "$Root\LICENSE" $Dist -ErrorAction SilentlyContinue
Copy-Item "$Root\THIRD-PARTY-NOTICES.md" $Dist -ErrorAction SilentlyContinue
# FFmpeg's own license travels with its DLLs.
if (Test-Path "$FfmpegRoot\LICENSE.txt") { Copy-Item "$FfmpegRoot\LICENSE.txt" "$Dist\FFMPEG-LICENSE.txt" }

# ONNX Runtime, which runs the AI tools' models (the models themselves are
# downloaded when first used): the official 1.22.0 build the app's own
# download uses (makeRuntime() in src\aimodels.cpp), checked by SHA-256,
# beside a1edit.exe, where the app looks first.
# Hashes as in makeRuntime().
$OrtName = "onnxruntime-win-$Arch-1.22.0"
$OrtSum = if ($Arch -eq "arm64") { "7008f7ff82f8e7de563a22f2b590e08e706a1289eba606b93de2b56edfb1e04b" } `
          else { "174c616efc0271194488642a72f1a514e01487da4dfe84c49296d66e40ebe0da" }
$OrtCache = Join-Path $BuildDir "onnxruntime"
$OrtZip = Join-Path $OrtCache "$OrtName.zip"
New-Item -ItemType Directory -Force -Path $OrtCache | Out-Null
if (-not (Test-Path $OrtZip) -or (Get-FileHash $OrtZip -Algorithm SHA256).Hash -ne $OrtSum) {
    Invoke-WebRequest "https://github.com/microsoft/onnxruntime/releases/download/v1.22.0/$OrtName.zip" -OutFile $OrtZip
    $got = (Get-FileHash $OrtZip -Algorithm SHA256).Hash
    if ($got -ne $OrtSum) { Remove-Item $OrtZip; throw "$OrtName.zip: SHA-256 is $got, expected $OrtSum" }
}
if (Test-Path "$OrtCache\$OrtName") { Remove-Item -Recurse -Force "$OrtCache\$OrtName" }
Expand-Archive $OrtZip -DestinationPath $OrtCache
Copy-Item "$OrtCache\$OrtName\lib\onnxruntime.dll", "$OrtCache\$OrtName\lib\onnxruntime_providers_shared.dll" $Dist
Copy-Item "$OrtCache\$OrtName\LICENSE" "$Dist\ONNXRUNTIME-LICENSE.txt"
Copy-Item "$OrtCache\$OrtName\ThirdPartyNotices.txt" "$Dist\ONNXRUNTIME-ThirdPartyNotices.txt"

# WinSparkle, which checks for updates and runs the new installer
# (src\updater.h): its DLL beside a1edit.exe, loaded at run time.
$WsVersion = "0.9.4"
$WsSum = "6037DF37FC263BD1650A1C4949681A9D40FFE991D01F35892A406CB5D103C976"
$WsZip = Join-Path $BuildDir "WinSparkle-$WsVersion.zip"
if (-not (Test-Path $WsZip) -or (Get-FileHash $WsZip -Algorithm SHA256).Hash -ne $WsSum) {
    Invoke-WebRequest "https://github.com/vslavik/winsparkle/releases/download/v$WsVersion/WinSparkle-$WsVersion.zip" -OutFile $WsZip
    $got = (Get-FileHash $WsZip -Algorithm SHA256).Hash
    if ($got -ne $WsSum) { Remove-Item $WsZip; throw "WinSparkle-$WsVersion.zip: SHA-256 is $got, expected $WsSum" }
}
$WsDir = Join-Path $BuildDir "winsparkle"
if (Test-Path $WsDir) { Remove-Item -Recurse -Force $WsDir }
Expand-Archive $WsZip -DestinationPath $WsDir
$WsArch = if ($Arch -eq "arm64") { "ARM64" } else { "x64" }
Copy-Item "$WsDir\WinSparkle-$WsVersion\$WsArch\Release\WinSparkle.dll" $Dist
Copy-Item "$WsDir\WinSparkle-$WsVersion\COPYING" "$Dist\WINSPARKLE-LICENSE.txt"

$Zip = Join-Path $Root "dist\A1Edit-$Version-windows-$Arch.zip"
if (Test-Path $Zip) { Remove-Item $Zip }
Compress-Archive -Path $Dist -DestinationPath $Zip
Write-Host "Packaged $Dist and $Zip"

if (Get-Command iscc -ErrorAction SilentlyContinue) {
    # Windows' file version takes numbers only: 0.0.1-beta is 0.0.1.0.
    $Numeric = ($Version -replace '^([0-9]+\.[0-9]+\.[0-9]+).*$', '$1') + ".0"
    iscc /Q "/DAppVersion=$Version" "/DAppNumericVersion=$Numeric" "/DSourceDir=$Dist" "/DOutputDir=$Root\dist" "/DArch=$Arch" "$Root\bin\a1edit.iss"
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed" }
    Write-Host "Packaged dist\A1Edit-$Version-windows-$Arch-setup.exe"
}
