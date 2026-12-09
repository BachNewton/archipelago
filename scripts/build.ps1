# Builds The Archipelago on Windows.
#
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1 [-Config debug|release|dev] [-Run] [-- app arguments]
#
# dev is the build to work in: its launcher rebuilds the app before starting an island. Start it
# with scripts\dev.ps1 (this script, -Config dev -Run), so the launcher has the compiler's setup.
#
# Needs Visual Studio 2022 (or its Build Tools) with the C++ workload, and git. vcpkg is
# cloned into ~\vcpkg on first use unless VCPKG_ROOT points at one already.
param(
  [ValidateSet('debug', 'release', 'dev')] [string] $Config = 'debug',
  [switch] $Run,
  [Parameter(ValueFromRemainingArguments)] [string[]] $AppArgs
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = Join-Path $HOME 'vcpkg' }
if (-not (Test-Path (Join-Path $env:VCPKG_ROOT 'vcpkg.exe'))) {
  if (-not (Test-Path $env:VCPKG_ROOT)) { git clone https://github.com/microsoft/vcpkg $env:VCPKG_ROOT }
  & (Join-Path $env:VCPKG_ROOT 'bootstrap-vcpkg.bat') -disableMetrics
}
$vcpkgRoot = $env:VCPKG_ROOT

# The compiler, CMake and Ninja come from Visual Studio's developer environment. Its scripts
# call Windows' own find.exe and vswhere.exe, so both go first on PATH for this process.
$installer = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$env:PATH = "$env:SystemRoot\System32;$installer;$env:PATH"
$vswhere = Join-Path $installer 'vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio 2022 with the C++ workload is required.' }
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
# The developer environment points VCPKG_ROOT at Visual Studio's own copy of vcpkg; use ours.
$env:VCPKG_ROOT = $vcpkgRoot

$preset = "windows-$Config"
cmake -S $root --preset $preset
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build (Join-Path $root "build\$preset")
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if ($Run) {
  & (Join-Path $root "build\$preset\bin\archipelago.exe") @AppArgs
  exit $LASTEXITCODE
}
