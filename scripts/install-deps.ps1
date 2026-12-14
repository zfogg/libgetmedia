param([switch]$NoHooks, [switch]$WithGo)
$ErrorActionPreference = 'Stop'
$isCi = $env:CI -eq 'true'
if ($isCi -and $env:RELEASE_ARCH -eq 'x86_64') {
    $llvmArchive = Join-Path $env:RUNNER_TEMP 'libgetmedia-llvm.tar.xz'
    $llvmRoot = Join-Path $env:RUNNER_TEMP 'libgetmedia-llvm'
    New-Item -ItemType Directory -Force $llvmRoot | Out-Null
    Invoke-WebRequest -Uri 'https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.5/clang%2Bllvm-23.1.5-x86_64-pc-windows-msvc.tar.xz' -OutFile $llvmArchive
    & "$env:SystemRoot/System32/tar.exe" -xf $llvmArchive -C $llvmRoot --strip-components 1
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $llvmBin = Join-Path $llvmRoot 'bin'
    $env:PATH = "$llvmBin;$env:PATH"
    $llvmBin | Out-File -FilePath $env:GITHUB_PATH -Encoding utf8 -Append
    "GETMEDIA_RELEASE_CC=$llvmBin/clang.exe" | Out-File -FilePath $env:GITHUB_ENV -Encoding utf8 -Append
    "GETMEDIA_RELEASE_CXX=$llvmBin/clang++.exe" | Out-File -FilePath $env:GITHUB_ENV -Encoding utf8 -Append
}
if ($isCi) {
    $NoHooks = $true
    if (-not $env:GETMEDIA_SETUP_BUILD_TYPE) { $env:GETMEDIA_SETUP_BUILD_TYPE = 'Release' }
    $needsTools = -not (Get-Command cmake -ErrorAction SilentlyContinue) -or -not (Get-Command ninja -ErrorAction SilentlyContinue) -or -not (Get-Command uv -ErrorAction SilentlyContinue)
    if (-not $needsTools) {
        $version = (cmake --version | Select-Object -First 1) -replace '^cmake version ', ''
        $needsTools = [version]$version -lt [version]'4.5'
    }
    if ($needsTools) {
        $ciBin = python (Join-Path $PSScriptRoot 'install-ci-tools.py')
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        $env:PATH = "$ciBin;$env:PATH"
    }
}
if ($isCi) { & (Join-Path $PSScriptRoot 'ci-media-deps.ps1') }
$required = @('git', 'cmake', 'ninja', 'clang', 'clang++', 'python')
if (-not $env:RAPLACE_EXECUTABLE) { $required += 'cargo' }
if ($WithGo) { $required += 'go' }
if (-not $isCi) { $required += 'dprint' }
foreach ($tool in $required) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "Required tool not found: $tool. Install it using your platform package manager."
    }
}
$pkgConfig = if ($env:PKG_CONFIG) { $env:PKG_CONFIG } elseif (Get-Command pkg-config -ErrorAction SilentlyContinue) { 'pkg-config' } else { 'pkgconf' }
if (-not (Get-Command $pkgConfig -ErrorAction SilentlyContinue)) { throw 'pkg-config or pkgconf is required for the media library.' }
& $pkgConfig --exists 'libcurl >= 7.85.0' 'libuv >= 1.34.0' libxml-2.0
if ($LASTEXITCODE -ne 0) { throw 'Install libcurl, libuv and libxml2 development packages and set PKG_CONFIG_PATH.' }
git submodule init
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
git submodule update --recursive
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake -P (Join-Path $PSScriptRoot 'bootstrap-raplace.cmake')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if (-not $NoHooks) {
    & (Join-Path $PSScriptRoot '../deps/dprint-pre-commit/scripts/install.ps1') '--variant=dprint'
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
cmake --version
clang --version
