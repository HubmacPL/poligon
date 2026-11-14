# The license texts a package carries: dot-sourced by package.ps1 and package_dev.ps1. Run from the
# repository's root.

# The license text in the header comment of one of our files that holds code of others:
# the lines indented under "under this license:" (or the file's own LICENSE).
function Get-HeaderLicense([string]$path) {
    $lines = Get-Content $path
    $start = ($lines | Select-String -SimpleMatch 'under this license:' | Select-Object -First 1).LineNumber
    $text = @()
    for ($i = $start; $i -lt $lines.Count; $i++) {
        if ($lines[$i] -notmatch '^//') { break }
        if ($lines[$i] -match '^//\s*$') { $text += ''; continue }
        if ($lines[$i] -notmatch '^//   ') { break }
        $text += $lines[$i].Substring(5)
    }
    return ($text -join "`r`n").Trim()
}

# Every library vcpkg installed for the programs (not the build tools), and the code of others
# built into the shaders.
function Copy-LicenseTexts([string]$licenses) {
    New-Item -ItemType Directory -Force $licenses | Out-Null
    $notShipped = @('directx-dxc', 'vcpkg-cmake', 'vcpkg-cmake-config', 'vcpkg-cmake-get-vars')
    foreach ($package in Get-ChildItem 'vcpkg_installed\x64-windows\share' -Directory) {
        $copyright = Join-Path $package.FullName 'copyright'
        if ($notShipped -notcontains $package.Name -and (Test-Path $copyright)) {
            Copy-Item $copyright (Join-Path $licenses "$($package.Name).txt")
        }
    }
    $shaders = 'engine\src\render\shaders'
    Copy-Item "$shaders\third_party\xegtao\LICENSE" (Join-Path $licenses 'xegtao.txt')
    Copy-Item "$shaders\third_party\fidelityfx_cas\LICENSE.txt" (Join-Path $licenses 'fidelityfx-cas.txt')
    Get-HeaderLicense "$shaders\common\atmosphere.hlsli" | Out-File -Encoding utf8 (Join-Path $licenses 'unreal-engine-sky-atmosphere.txt')
    Get-HeaderLicense "$shaders\post\agx.hlsli" | Out-File -Encoding utf8 (Join-Path $licenses 'agx-minimal.txt')
}
