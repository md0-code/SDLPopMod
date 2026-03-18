<#
.SYNOPSIS
    Build, test, and/or package SDLPopMod for Windows.

.DESCRIPTION
    Single Windows entry-point for building, testing, and packaging.
    Pass one or more mode keywords as positional arguments.

.PARAMETER Mode
    One or more keywords controlling what to do:
      test    – run CTest after building
      clean   – wipe the build output before configuring
      rebuild – shorthand for "clean test"
            dist    – create a release archive after building

.PARAMETER DistDir
        Output archive directory path, relative to the repo root.
    Default: dist

.PARAMETER SdlpopmodBuildDir
    Directory that receives SDLPopMod.dll and runtime DLLs.
    Default: build\vcpkg-debug

.PARAMETER PrinceDir
    Root of the integrated SDLPoP clone; prince.exe lands here after the
    integrated SDLPoP build runs.
    Default: build\integrated-sdlpop\SDLPoP

.PARAMETER Configuration
    Build configuration (Debug or Release). Default: Debug

.PARAMETER SkipPatch
    Skip applying SDLPoP source patches before building the integrated game.
    Useful when PrinceDir already points to a patched checkout.

.NOTES
    The integrated SDLPoP checkout under build/ is treated as disposable.
    The script clones or refreshes it from upstream before building.

.EXAMPLE
    # Build only
    .\scripts\build-win.ps1

.EXAMPLE
    # Build and run tests
    .\scripts\build-win.ps1 test

.EXAMPLE
    # Clean build + tests + package dist
    .\scripts\build-win.ps1 rebuild dist

.EXAMPLE
    # Release build + package
    .\scripts\build-win.ps1 dist -Configuration Release -DistDir dist-release
#>
param(
    [Parameter(Position = 0)]
    [ValidateSet('test', 'clean', 'rebuild', 'dist')]
    [string[]]$Mode = @(),

    [string]$DistDir           = 'dist',
    [string]$SdlpopmodBuildDir = 'build\vcpkg-debug',
    [string]$PrinceDir         = 'build\integrated-sdlpop\SDLPoP',

    [ValidateSet('Debug', 'Release')]
    [string]$Configuration     = 'Debug',

    [switch]$SkipPatch
)

$ErrorActionPreference = 'Stop'

# Script lives in scripts/, so repo root is one level up
$repoRoot = Split-Path -Parent $PSScriptRoot

$runTests = $false
$doClean  = $false
$makeDist = $false

foreach ($item in $Mode) {
    switch ($item) {
        'test'    { $runTests = $true }
        'clean'   { $doClean  = $true }
        'rebuild' { $doClean  = $true; $runTests = $true }
        'dist'    { $makeDist = $true }
    }
}

# Resolve all paths to absolute
$DistDir           = Join-Path $repoRoot $DistDir
$SdlpopmodBuildDir = Join-Path $repoRoot $SdlpopmodBuildDir
$PrinceDir         = Join-Path $repoRoot $PrinceDir

$presetName = if ($Configuration -eq 'Release') { 'vcpkg-release' } else { 'vcpkg-debug' }
$patchDir = Join-Path $repoRoot 'sdlpop_patch'
$sdlpopGitUrl = 'https://github.com/NagyD/SDLPoP.git'
$sdlpopGitBranch = 'master'
$sdlpopmodPackageRevision = '01'

# ---------------------------------------------------------------------------
# Helper: activate the VS developer environment in the current process.
# Tries the DevShell module first; falls back to importing VsDevCmd.bat env.
# ---------------------------------------------------------------------------
function Initialize-VsDevEnvironment {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) {
        throw 'vswhere.exe not found. Visual Studio Build Tools must be installed.'
    }

    $vsInstallDir = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath | Select-Object -First 1
    if (-not $vsInstallDir) {
        throw 'No Visual Studio installation with C++ tools found.'
    }

    Remove-Item Env:CC  -ErrorAction SilentlyContinue
    Remove-Item Env:CXX -ErrorAction SilentlyContinue

    $devShellDll = Join-Path $vsInstallDir 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
    if (Test-Path $devShellDll) {
        Import-Module $devShellDll
        Microsoft.VisualStudio.DevShell\Enter-VsDevShell `
            -VsInstallPath $vsInstallDir `
            -SkipAutomaticLocation `
            -DevCmdArguments '-arch=amd64 -host_arch=amd64'
        return
    }

    # Fallback: capture env from VsDevCmd.bat via cmd.exe
    $vsDevCmd = Join-Path $vsInstallDir 'Common7\Tools\VsDevCmd.bat'
    if (-not (Test-Path $vsDevCmd)) {
        throw "Neither Microsoft.VisualStudio.DevShell.dll nor VsDevCmd.bat found under: $vsInstallDir"
    }

    $dump = & cmd.exe /d /c "call `"$vsDevCmd`" -arch=amd64 -host_arch=amd64 >nul && set"
    if ($LASTEXITCODE -ne 0) { throw 'Failed to import VS developer environment.' }

    foreach ($line in $dump) {
        $sep = $line.IndexOf('=')
        if ($sep -le 0) { continue }
        Set-Item -Path ("Env:" + $line.Substring(0, $sep)) -Value $line.Substring($sep + 1)
    }
}

# ---------------------------------------------------------------------------
# Helper: ensure VCPKG_ROOT is set and points to a valid vcpkg installation.
# ---------------------------------------------------------------------------
function Resolve-VcpkgRoot {
    if ($env:VCPKG_ROOT -and
        (Test-Path (Join-Path $env:VCPKG_ROOT 'scripts\buildsystems\vcpkg.cmake'))) {
        return $env:VCPKG_ROOT
    }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vsInstallDir = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath | Select-Object -First 1
    if (-not $vsInstallDir) { throw 'Cannot locate Visual Studio to find vcpkg.' }

    $candidate = Join-Path $vsInstallDir 'VC\vcpkg'
    if (-not (Test-Path (Join-Path $candidate 'scripts\buildsystems\vcpkg.cmake'))) {
        throw "Visual Studio's bundled vcpkg not found under: $candidate"
    }

    $env:VCPKG_ROOT = $candidate
    return $candidate
}

function Test-PrincePatchMarkers {
    $sdlpopSrc = Join-Path $PrinceDir 'src'
    $cmakeFile = Join-Path $sdlpopSrc 'CMakeLists.txt'
    $menuFile = Join-Path $sdlpopSrc 'menu.c'
    $seg000File = Join-Path $sdlpopSrc 'seg000.c'
    $seg009File = Join-Path $sdlpopSrc 'seg009.c'

    return (
        (Select-String -Path $cmakeFile -SimpleMatch 'SDLPOPMOD_SOURCE_DIR' -Quiet) -and
        (Select-String -Path $menuFile -SimpleMatch 'PAUSE_MENU_CUSTOM_LEVELS' -Quiet) -and
        (Select-String -Path $seg000File -SimpleMatch 'sdlpopmod_on_return_to_menu();' -Quiet) -and
        (Select-String -Path $seg009File -SimpleMatch 'sdlpopmod_init();' -Quiet)
    )
}

function Apply-PrincePatches {
    foreach ($patchName in @('CMakeLists.patch', 'menu.patch', 'init.patch')) {
        $patchPath = Join-Path $patchDir $patchName
        git -C $PrinceDir apply --check $patchPath | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Patch check failed: $patchName" }
        git -C $PrinceDir apply $patchPath
        if ($LASTEXITCODE -ne 0) { throw "Patch apply failed: $patchName" }
    }
}

function Ensure-IntegratedPrinceSource {
    $princeParent = Split-Path -Parent $PrinceDir
    $gitDir = Join-Path $PrinceDir '.git'

    if (-not (Test-Path $princeParent)) {
        New-Item -ItemType Directory -Force -Path $princeParent | Out-Null
    }

    if (-not (Test-Path $PrinceDir)) {
        Write-Host "Cloning SDLPoP from $sdlpopGitUrl ..."
        & git clone --branch $sdlpopGitBranch --depth 1 $sdlpopGitUrl $PrinceDir
        if ($LASTEXITCODE -ne 0) { throw 'Failed to clone SDLPoP.' }
        return
    }

    if (-not (Test-Path $gitDir)) {
        throw "PrinceDir exists but is not a git checkout:`n  $PrinceDir"
    }

    Write-Host 'Refreshing SDLPoP checkout ...'
    & git -C $PrinceDir fetch --depth 1 origin $sdlpopGitBranch
    if ($LASTEXITCODE -ne 0) { throw 'Failed to fetch latest SDLPoP sources.' }

    & git -C $PrinceDir reset --hard ("origin/" + $sdlpopGitBranch)
    if ($LASTEXITCODE -ne 0) { throw 'Failed to reset SDLPoP checkout to upstream.' }

    & git -C $PrinceDir clean -fd
    if ($LASTEXITCODE -ne 0) { throw 'Failed to clean SDLPoP checkout.' }
}

function Build-IntegratedPrince {
    Ensure-IntegratedPrinceSource

    $sdlpopSrc = Join-Path $PrinceDir 'src'
    $buildDir = Join-Path $PrinceDir (Join-Path 'build' ('vcpkg-' + $Configuration.ToLowerInvariant()))
    $sdlpopmodSourceDir = (Join-Path $repoRoot 'src') -replace '\\', '/'
    $vcpkgManifestDir = $repoRoot -replace '\\', '/'
    $princeExe = Join-Path $PrinceDir 'prince.exe'

    if (-not (Test-Path (Join-Path $repoRoot 'vcpkg.json'))) {
        throw "Could not find vcpkg.json under: $repoRoot"
    }
    if (-not (Test-Path $sdlpopSrc)) {
        throw "Could not find SDLPoP src directory under: $PrinceDir"
    }
    if (-not $SkipPatch -and -not (Test-PrincePatchMarkers)) {
        Apply-PrincePatches
    }
    if ($doClean -and (Test-Path $buildDir)) {
        Remove-Item -Recurse -Force $buildDir
    }

    Push-Location $PrinceDir
    try {
        $cmakeArgs = @(
            '-S', 'src',
            '-B', $buildDir,
            '-G', 'Ninja',
            "-DCMAKE_BUILD_TYPE=$Configuration",
            '-DCMAKE_C_COMPILER=cl',
            "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake",
            '-DVCPKG_FEATURE_FLAGS=manifests',
            "-DVCPKG_MANIFEST_DIR=$vcpkgManifestDir",
            "-DSDLPOPMOD_SOURCE_DIR=$sdlpopmodSourceDir"
        )
        & cmake @cmakeArgs
        if ($LASTEXITCODE -ne 0) { throw 'integrated prince configure failed.' }

        & cmake --build $buildDir
        if ($LASTEXITCODE -ne 0) { throw 'integrated prince build failed.' }
    }
    finally { Pop-Location }

    if (-not (Test-Path $princeExe)) {
        throw "prince.exe not found at:`n  $princeExe"
    }
}

function Get-PackageVersion {
    $versionSources = @(
        @{
            Path = Join-Path $PrinceDir 'src\config.h'
            Pattern = '^\s*#define\s+SDLPOP_VERSION\s+"([^"]+)"'
        },
        @{
            Path = Join-Path $PrinceDir 'src\CMakeLists.txt'
            Pattern = '^\s*set\s*\(\s*SDLPoP_VERSION\s+"([^"]+)"\s*\)'
        }
    )

    $versionText = $null
    foreach ($source in $versionSources) {
        if (-not (Test-Path $source.Path)) {
            continue
        }

        $match = Select-String -Path $source.Path -Pattern $source.Pattern | Select-Object -First 1
        if ($match) {
            $versionText = $match.Matches[0].Groups[1].Value
            break
        }
    }

    if (-not $versionText) {
        $searchedPaths = ($versionSources | ForEach-Object { $_.Path }) -join "`n  "
        throw "Could not determine SDLPoP version. Checked:`n  $searchedPaths"
    }

    $sdlpopVersionDigits = ($versionText -replace '[^0-9]', '')
    if (-not $sdlpopVersionDigits) {
        throw "Could not normalize SDLPoP version from:`n  $versionText"
    }

    return ($sdlpopVersionDigits + '_' + $sdlpopmodPackageRevision)
}

function New-DistArchive {
    $packageVersion = Get-PackageVersion
    $archiveBase = "SDLPopMod-v$packageVersion-win"
    $archivePath = Join-Path $DistDir ($archiveBase + '.zip')
    $stagingRoot = Join-Path $repoRoot (Join-Path 'build' ('package-' + [guid]::NewGuid().ToString('N')))
    $packageRoot = Join-Path $stagingRoot $archiveBase
    $dataDir = Join-Path $PrinceDir 'data'
    $iniFile = Join-Path $PrinceDir 'SDLPoP.ini'

    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
    if (Test-Path $archivePath) {
        Remove-Item -Force $archivePath
    }

    try {
        New-Item -ItemType Directory -Force -Path $packageRoot | Out-Null

        Write-Host 'Copying SDLPopMod.dll ...'
        Copy-Item $hookDll -Destination $packageRoot

        Write-Host 'Copying runtime DLLs (from sdlpopmod build) ...'
        Get-ChildItem (Join-Path $SdlpopmodBuildDir '*.dll') |
            Where-Object { $_.Name -notlike 'SDLPopMod*' -and $_.Name -notlike 'sqlite3*' } |
            Copy-Item -Destination $packageRoot

        Write-Host 'Copying prince.exe ...'
        Copy-Item $princeExe -Destination $packageRoot

        Write-Host 'Copying runtime DLLs (from prince dir) ...'
        Get-ChildItem (Join-Path $PrinceDir '*.dll') |
            Where-Object { $_.Name -notlike 'sqlite3*' } |
            Copy-Item -Destination $packageRoot -Force

        if (Test-Path $dataDir) {
            Write-Host 'Copying data/ ...'
            Copy-Item -Recurse $dataDir -Destination $packageRoot -Force
        } else {
            Write-Warning "data/ not found at $dataDir — game will not run without game assets."
        }

        if (Test-Path $iniFile) {
            Write-Host 'Copying SDLPoP.ini ...'
            Copy-Item $iniFile -Destination $packageRoot
        } else {
            Write-Warning "SDLPoP.ini not found at $PrinceDir"
        }

        New-Item -ItemType Directory -Force -Path (Join-Path $packageRoot 'replays') | Out-Null

        Write-Host "Creating archive $archivePath ..."
        Compress-Archive -Path $packageRoot -DestinationPath $archivePath -CompressionLevel Optimal
    }
    finally {
        if (Test-Path $stagingRoot) {
            Remove-Item -Recurse -Force $stagingRoot
        }
    }

    Write-Host ''
    Write-Host "Release archive ready: $archivePath" -ForegroundColor Green
}

# ===========================================================================
# 1. Environment setup
# ===========================================================================
Write-Host ''
Write-Host '=== Activating VS developer environment ===' -ForegroundColor Cyan
Initialize-VsDevEnvironment
$null = Resolve-VcpkgRoot

# ===========================================================================
# 2. Optionally clean build output
# ===========================================================================
if ($doClean -and (Test-Path $SdlpopmodBuildDir)) {
    Write-Host "Cleaning $SdlpopmodBuildDir ..."
    Remove-Item -Recurse -Force $SdlpopmodBuildDir
}

# ===========================================================================
# 3. CMake configure + build (hook DLL + test runner)
# ===========================================================================
Write-Host ''
Write-Host "=== Building sdlpopmod ($presetName) ===" -ForegroundColor Cyan

Push-Location $repoRoot
try {
    & cmake --preset $presetName
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    & cmake --build --preset "build-$presetName"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
finally { Pop-Location }

Write-Host ''
Write-Host 'Build completed successfully.' -ForegroundColor Green

# ===========================================================================
# 4. Optionally run tests
# ===========================================================================
if ($runTests) {
    Write-Host ''
    Write-Host '=== Running tests ===' -ForegroundColor Cyan
    Push-Location $repoRoot
    try {
        & ctest --preset "test-$presetName" --output-on-failure
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
    finally { Pop-Location }

    Write-Host 'Tests completed successfully.' -ForegroundColor Green
}

if (-not $makeDist) { exit 0 }

# ===========================================================================
# 5. Build integrated prince
# ===========================================================================
Write-Host ''
Write-Host '=== Building integrated prince ===' -ForegroundColor Cyan
Build-IntegratedPrince

# ===========================================================================
# 6. Verify build outputs
# ===========================================================================
$hookDll   = Join-Path $SdlpopmodBuildDir 'SDLPopMod.dll'
$princeExe = Join-Path $PrinceDir 'prince.exe'

if (-not (Test-Path $hookDll)) {
    throw "SDLPopMod.dll not found at:`n  $hookDll"
}
if (-not (Test-Path $princeExe)) {
    throw "prince.exe not found at:`n  $princeExe"
}

# ===========================================================================
# 7. Create release archive
# ===========================================================================
Write-Host ''
Write-Host '=== Creating release archive ===' -ForegroundColor Cyan

if ($doClean -and (Test-Path $DistDir)) {
    Write-Host "Cleaning existing archive output directory: $DistDir"
    Remove-Item -Recurse -Force $DistDir
}

New-DistArchive
