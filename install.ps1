# Installs the latest A1Edit on Windows, for the current user (no administrator
# prompt unless the Microsoft Visual C++ runtime is missing or out of date):
#
#   irm https://raw.githubusercontent.com/panelab/a1edit/master/install.ps1 | iex
#
# $env:A1EDIT_VERSION = "0.0.1-beta" picks a version; $env:A1EDIT_ALL_USERS = "1"
# installs for everyone on the PC (asks for administrator rights).
# The installer is checked against the release's SHA256SUMS.txt before it runs.
# A1Edit then keeps itself up to date (Help > Check for Updates).

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # Invoke-WebRequest is many times slower with the bar
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

function Install-A1Edit {
    $repo = 'https://github.com/panelab/a1edit'

    $arch = $env:PROCESSOR_ARCHITEW6432
    if (-not $arch) { $arch = $env:PROCESSOR_ARCHITECTURE }
    switch ($arch) {
        'AMD64' { $arch = 'x64' }
        'ARM64' { $arch = 'arm64' }
        default { throw "A1Edit needs 64-bit Windows (x64 or ARM64); this PC is $arch." }
    }

    $version = $env:A1EDIT_VERSION
    if (-not $version) {
        # The latest release's page redirects to .../releases/tag/v<version>.
        $req = [Net.HttpWebRequest]::Create("$repo/releases/latest")
        $req.AllowAutoRedirect = $false
        $req.UserAgent = 'a1edit-install'
        $resp = $req.GetResponse()
        $location = $resp.Headers['Location']
        $resp.Close()
        if ($location -notmatch '/tag/v([^/]+)$') { throw "Couldn't find the latest A1Edit release." }
        $version = $Matches[1]
    }
    $version = $version.TrimStart('v')

    $file = "A1Edit-$version-windows-$arch-setup.exe"
    $base = "$repo/releases/download/v$version"
    $dir = Join-Path ([IO.Path]::GetTempPath()) ("a1edit-install-" + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $dir | Out-Null
    try {
        Write-Host "Downloading A1Edit $version for Windows $arch..."
        $setup = Join-Path $dir $file
        Invoke-WebRequest -UseBasicParsing -Uri "$base/$file" -OutFile $setup
        $sums = (Invoke-WebRequest -UseBasicParsing -Uri "$base/SHA256SUMS.txt").Content
        if ($sums -is [byte[]]) { $sums = [Text.Encoding]::UTF8.GetString($sums) }
        $line = ($sums -split "`n") | Where-Object { $_ -match "^\s*([0-9a-fA-F]{64})\s+\*?$([regex]::Escape($file))\s*$" } | Select-Object -First 1
        if (-not $line) { throw "$file isn't listed in the release's SHA256SUMS.txt." }
        $expected = ($line.Trim() -split '\s+')[0].ToLower()
        $actual = (Get-FileHash -Algorithm SHA256 -Path $setup).Hash.ToLower()
        if ($actual -ne $expected) { throw "The download is damaged (SHA-256 $actual, expected $expected). Nothing was installed." }

        Write-Host "Installing..."
        $scope = if ($env:A1EDIT_ALL_USERS -eq '1') { '/ALLUSERS' } else { '/CURRENTUSER' }
        $p = Start-Process -FilePath $setup -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/SP-', '/NORESTART', $scope -Wait -PassThru
        if ($p.ExitCode -ne 0) { throw "The installer stopped with code $($p.ExitCode)." }
        Write-Host "Installed A1Edit $version. Start it from the Start menu."
    }
    finally {
        Remove-Item -Recurse -Force -Path $dir -ErrorAction SilentlyContinue
    }
}

Install-A1Edit
