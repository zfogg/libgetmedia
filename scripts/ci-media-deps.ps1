param()
$ErrorActionPreference = 'Stop'
if (-not $env:VCPKG_INSTALLATION_ROOT -or -not $env:GITHUB_WORKSPACE) {
    throw 'VCPKG_INSTALLATION_ROOT and GITHUB_WORKSPACE are required on CI.'
}
$configuration = if ($env:GETMEDIA_SETUP_BUILD_TYPE) { $env:GETMEDIA_SETUP_BUILD_TYPE } else { 'Release' }
$isArm = $env:RELEASE_ARCH -eq 'arm64' -or $env:PROCESSOR_ARCHITECTURE -eq 'ARM64'
$triplet = if ($isArm) { 'arm64-windows' } else { 'x64-windows' }
$platform = if ($isArm) { 'Windows-arm64-clang' } else { 'Windows-amd64-clang' }
$cache = Join-Path $env:GITHUB_WORKSPACE ".cmake-cache/$configuration"
$buildRoot = Join-Path $cache "build/$platform/vcpkg"
$env:VCPKG_DOWNLOADS = Join-Path $cache "src/$platform/vcpkg-downloads"
$installRoot = Join-Path $buildRoot 'installed'
$vcpkg = Join-Path $env:VCPKG_INSTALLATION_ROOT 'vcpkg.exe'
& $vcpkg install "curl:$triplet" "libuv:$triplet" "libxml2:$triplet" "pkgconf:$triplet" `
    "--x-install-root=$installRoot" "--x-buildtrees-root=$buildRoot/buildtrees" `
    "--x-packages-root=$buildRoot/packages" --disable-metrics
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$prefix = Join-Path $installRoot $triplet
$pkg = Join-Path $prefix 'tools/pkgconf/pkgconf.exe'
if (-not (Test-Path -LiteralPath $pkg)) { throw "pkgconf was not installed: $pkg" }
$env:PKG_CONFIG = $pkg
$env:PKG_CONFIG_PATH = "$(Join-Path $prefix 'lib/pkgconfig');$(Join-Path $prefix 'share/pkgconfig')"
$env:PATH = "$(Join-Path $prefix 'bin');$env:PATH"
if ($env:GITHUB_ENV) {
    "PKG_CONFIG=$pkg" | Out-File -FilePath $env:GITHUB_ENV -Encoding utf8 -Append
    "PKG_CONFIG_PATH=$env:PKG_CONFIG_PATH" | Out-File -FilePath $env:GITHUB_ENV -Encoding utf8 -Append
}
if ($env:GITHUB_PATH) { (Join-Path $prefix 'bin') | Out-File -FilePath $env:GITHUB_PATH -Encoding utf8 -Append }
& $pkg --exists 'libcurl >= 7.85.0' 'libuv >= 1.34.0' libxml-2.0
if ($LASTEXITCODE -ne 0) { throw 'Installed media dependency metadata is incomplete.' }
