# Makes a release of a build: builds it, packs it with Velopack (a portable zip, an installer
# and the update packages) and, with -Publish, publishes it as a release of the build's GitHub
# repository, where installed copies find it as an update.
#
#   powershell -ExecutionPolicy Bypass -File scripts\release.ps1 [-Build archipelago] [-Publish]
#
# The version is the one in builds\<build>.json: raise it there before publishing. Publishing
# uses the GitHub CLI's token for the BachNewton account. Needs vpk (dotnet tool install -g vpk)
# at the version of Velopack the app links (cmake\Velopack.cmake).
param(
  [string] $Build = 'archipelago',
  [switch] $Publish
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$definition = Get-Content (Join-Path $root "builds\$Build.json") -Raw | ConvertFrom-Json
$version = $definition.version
$repository = $definition.updates
Write-Host "Releasing $($definition.name) $version"

& (Join-Path $PSScriptRoot 'build.ps1') -Config release
if ($LASTEXITCODE) { exit $LASTEXITCODE }

# Only the executable ships: shaders, fonts and the islands are all inside it.
$work = Join-Path $root "build\release\$Build"
$stage = Join-Path $work 'stage'
$packages = Join-Path $work 'packages'
# Packages start empty each run: the previous release comes down from GitHub below, and anything
# left from an earlier run, such as a pack that wasn't published, would stop this version packing.
Remove-Item -Recurse -Force $stage, $packages -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $stage, $packages | Out-Null
Copy-Item (Join-Path $root "build\windows-release\bin\$Build.exe") $stage

$token = $null
if ($Publish) {
  $token = gh auth token --user BachNewton
  if (-not $token) { throw 'No GitHub token for BachNewton: sign in with gh auth login.' }
}

# The previous release, so this one can include a small delta update from it. The first release has none.
$downloadArgs = @('download', 'github', '--repoUrl', $repository, '--outputDir', $packages)
if ($token) { $downloadArgs += @('--token', $token) }
vpk @downloadArgs
if ($LASTEXITCODE) { Write-Host 'No earlier release to build a delta from.' }

vpk pack --packId $Build --packVersion $version --packDir $stage --mainExe "$Build.exe" --runtime win-x64 `
  --packTitle $definition.name --packAuthors $definition.studio `
  --icon (Join-Path $root "builds\$($definition.icon)") --outputDir $packages
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if ($Publish) {
  vpk upload github --repoUrl $repository --token $token --publish `
    --releaseName "$($definition.name) $version" --tag "v$version" --outputDir $packages
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
  Write-Host "Published $repository/releases/tag/v$version"
} else {
  Write-Host "Packed into $packages (not published; add -Publish to publish)"
}
