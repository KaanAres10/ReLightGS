<#
.SYNOPSIS
    One-shot bootstrap for ReLightGS on Windows.

.DESCRIPTION
    Installs every build prerequisite that is missing (Vulkan SDK, CMake, Git,
    Python, ffmpeg, Visual Studio 2022 C++ Build Tools) via winget, creates the
    Python virtual environment used by the evaluation / segmentation scripts,
    then configures and builds the Release executable.

    Idempotent: anything already present is detected and skipped, so it is safe
    to re-run.

.PARAMETER SkipInstall
    Do not touch winget. Only build the venv and compile.
    Use this once the toolchain is installed.

.PARAMETER SkipBuild
    Install/verify the toolchain but do not configure or compile.

.PARAMETER NoPython
    Skip creating the Python virtual environment (only needed for the
    evaluation pipeline and the material-segmentation tooling).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\setup.ps1
.EXAMPLE
    .\setup.ps1 -SkipInstall      # toolchain already installed; just build
#>

param(
    [switch] $SkipInstall,
    [switch] $SkipBuild,
    [switch] $NoPython
)

$ErrorActionPreference = 'Stop'
$repoRoot = $PSScriptRoot

# ── helpers ──────────────────────────────────────────────────────────────────
function Write-Phase($msg) { Write-Host "`n==> $msg" -ForegroundColor Green }
function Write-Info($msg)  { Write-Host "    $msg"   -ForegroundColor DarkGray }
function Have($cmd)        { [bool](Get-Command $cmd -ErrorAction SilentlyContinue) }

# Re-read PATH / VULKAN_SDK from the registry into this process, so tools that
# winget just installed become visible WITHOUT reopening the terminal.
function Reload-Env {
    $sysPath = [Environment]::GetEnvironmentVariable("Path", "Machine")
    $usrPath = [Environment]::GetEnvironmentVariable("Path", "User")
    $env:Path = $sysPath + ";" + $usrPath
    $env:VULKAN_SDK = [Environment]::GetEnvironmentVariable("VULKAN_SDK", "Machine")
}

# Locate a Visual Studio install that has the C++ (x64) toolset CMake compiles
# with. Returns the install path, or $null. vswhere first, then a vcvarsall scan.
function Get-VsCppPath {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        # -version '[17.0,)' = VS 2022 or newer. The project is C++20 (REQUIRED),
        # which VS 2019 / v142 only partially supports, so 2019 does not count as a
        # usable toolset here - a 2019-only machine will install 2022 Build Tools.
        $p = & $vswhere -latest -products * `
                 -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
                 -version '[17.0,)' `
                 -property installationPath 2>$null
        if ($p) { return $p }
    }
    foreach ($root in @("$env:ProgramFiles\Microsoft Visual Studio",
                        "${env:ProgramFiles(x86)}\Microsoft Visual Studio")) {
        if (-not (Test-Path $root)) { continue }
        # VS lays installs out as ...\Microsoft Visual Studio\<year>\<edition>\...
        # Only accept 2022+, matching the vswhere -version '[17.0,)' filter above.
        $bat = Get-ChildItem -Path $root -Recurse -Filter 'vcvarsall.bat' -ErrorAction SilentlyContinue |
               Where-Object { $_.FullName -match '\\Microsoft Visual Studio\\(\d{4})\\' -and [int]$Matches[1] -ge 2022 } |
               Select-Object -First 1
        if ($bat) { return ($bat.FullName | Split-Path | Split-Path | Split-Path) }
    }
    return $null
}

# Map the newest installed VS 2022+ (with the C++ x64 toolset) to its CMake
# generator name, so the build works whether the machine has VS 2022 or 2026 - not
# just a hardcoded version. VS 2019 is excluded on purpose (insufficient C++20).
# Returns $null if undeterminable (CMake then picks its own default VS generator).
function Get-VsGenerator {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $ver = & $vswhere -latest -products * `
                  -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
                  -version '[17.0,)' `
                  -property installationVersion 2>$null
        if ($ver) {
            switch ([int]($ver.Split('.')[0])) {
                18 { return 'Visual Studio 18 2026' }
                17 { return 'Visual Studio 17 2022' }
            }
        }
    }
    return $null
}

Push-Location $repoRoot
try {
    Write-Host "============================================" -ForegroundColor Cyan
    Write-Host " ReLightGS Setup" -ForegroundColor Cyan
    Write-Host "============================================" -ForegroundColor Cyan

    # ── [1/4] toolchain (winget) ─────────────────────────────────────────────
    # Each entry: friendly name, a probe command proving it is installed, and the
    # winget package id used to install it when the probe fails.
    $tools = @(
        @{ name = 'Git';        probe = 'git';              id = 'Git.Git' },
        @{ name = 'CMake';      probe = 'cmake';            id = 'Kitware.CMake' },
        @{ name = 'Python 3';   probe = 'python';           id = 'Python.Python.3.12' },
        @{ name = 'ffmpeg';     probe = 'ffmpeg';           id = 'Gyan.FFmpeg' },
        @{ name = 'Vulkan SDK'; probe = 'glslangValidator'; id = 'KhronosGroup.VulkanSDK' }
    )

    if ($SkipInstall) {
        Write-Phase '[1/3] Build tools  (skipped: -SkipInstall)'
    } else {
        Write-Phase '[1/3] Checking / installing build tools'
        if (-not (Have 'winget')) {
            Write-Warning @'
winget (the Windows Package Manager) was not found, so tools cannot be installed
automatically. Install "App Installer" from the Microsoft Store, or install the
prerequisites manually (see README.md), then re-run with -SkipInstall.
'@
        } else {
            # Refresh PATH / VULKAN_SDK first, so tools installed on a PREVIOUS run
            # (but not yet visible to this terminal) are detected and skipped here,
            # instead of being needlessly reinstalled.
            Reload-Env

            foreach ($t in $tools) {
                if (Have $t.probe) {
                    Write-Info ("[ok]      {0} already installed" -f $t.name)
                } else {
                    Write-Host ("    [install] {0}  ({1})" -f $t.name, $t.id) -ForegroundColor Yellow
                    winget install --id $t.id -e --accept-package-agreements --accept-source-agreements --silent
                }
            }

            # Visual Studio C++ toolset (the actual compiler/linker CMake uses).
            if (Get-VsCppPath) {
                Write-Info '[ok]      Visual Studio C++ toolset detected'
            } else {
                Write-Host '    [install] Visual Studio 2022 Build Tools (C++ workload)' -ForegroundColor Yellow
                winget install --id Microsoft.VisualStudio.2022.BuildTools -e `
                    --accept-package-agreements --accept-source-agreements --silent `
                    --override '--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'
            }

            # Pull the freshly-installed tools onto PATH for the rest of this run.
            Reload-Env

            Write-Host @'

    NOTE: if anything was just installed (especially the Vulkan SDK or the VS
    C++ toolset), CLOSE and REOPEN your terminal so the new PATH / VULKAN_SDK
    variables take effect, then re-run:  .\setup.ps1 -SkipInstall
'@ -ForegroundColor Yellow
        }
    }

    # ── [2/3] python virtual environment ─────────────────────────────────────
    if ($NoPython) {
        Write-Phase '[2/3] Python venv  (skipped: -NoPython)'
    } else {
        Write-Phase '[2/3] Python virtual environment (.venv)'
        if (Have 'python') {
            if (-not (Test-Path '.venv')) { python -m venv .venv }
            $venvPy = Join-Path $repoRoot '.venv\Scripts\python.exe'
            & $venvPy -m pip install --upgrade pip
            # Core deps for evaluation/*.py. LPIPS (torch) is heavy and optional.
            & $venvPy -m pip install numpy pillow
            Write-Info 'Installed: numpy, pillow'
            Write-Info '(Optional LPIPS metric)  .\.venv\Scripts\python -m pip install torch lpips'
        } else {
            Write-Warning 'python not on PATH yet - skipping venv. Re-run after reopening the terminal.'
        }
    }

    # ── [4/4] configure + build (Release) ────────────────────────────────────
    if ($SkipBuild) {
        Write-Phase '[3/3] Build  (skipped: -SkipBuild)'
    } else {
        Write-Phase '[3/3] Configuring and building (Release)'

        if (-not (Have 'cmake')) {
            throw 'cmake not found. Reopen the terminal (so PATH updates) or install CMake, then re-run.'
        }
        if (-not (Have 'glslangValidator')) {
            throw 'Vulkan SDK not found (glslangValidator missing). Reopen the terminal after installing the SDK, then re-run.'
        }
        if (-not (Get-VsCppPath)) {
            throw @'
No Visual Studio C++ toolset found - CMake cannot compile without it. Install
Visual Studio 2022 (or Build Tools) with the "Desktop development with C++"
workload, reopen the terminal, then re-run. (Running setup.ps1 without
-SkipInstall installs it for you.)
'@
        }

        # Build path matches the .vscode config and the run_*.ps1 scripts, which
        # expect build\Release\apps\viewer\Release\3dgs_viewer.exe
        $buildDir = Join-Path $repoRoot 'build\Release'
        # Force the Visual Studio generator that matches the installed VS (2022 or
        # 2026), so CMake never silently falls back to Ninja or to a version that is
        # not installed.
        $gen = Get-VsGenerator
        if ($gen) {
            Write-Info "Generator: $gen"
            cmake -G $gen -A x64 -S . -B $buildDir
        } else {
            cmake -A x64 -S . -B $buildDir
        }
        cmake --build $buildDir --config Release --target 3dgs_viewer

        $exe = Join-Path $buildDir 'apps\viewer\Release\3dgs_viewer.exe'
        if (-not (Test-Path $exe)) { throw "Build finished but executable not found at $exe" }
        Write-Info "Built: $exe"
    }

    # ── done ─────────────────────────────────────────────────────────────────
    Write-Host "`n============================================" -ForegroundColor Cyan
    Write-Host " Setup complete." -ForegroundColor Cyan
    Write-Host "============================================" -ForegroundColor Cyan
    Write-Host "Next:" -ForegroundColor Green
    Write-Host "  .\fetch_assets.ps1 -What scenes" -ForegroundColor Green -NoNewline
    Write-Host "                                       # download pretrained scenes" -ForegroundColor DarkGray
    Write-Host "  .\build\Release\apps\viewer\Release\3dgs_viewer.exe data\garden\garden.ply" -ForegroundColor Green -NoNewline
    Write-Host "   # run the viewer" -ForegroundColor DarkGray
}
finally {
    Pop-Location
}
