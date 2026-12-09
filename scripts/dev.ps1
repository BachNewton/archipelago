# Starts a development session: builds the dev build and opens the launcher, which rebuilds
# each island before starting it. Arguments pass on to the app, such as --launch sandbox.
#
#   powershell -ExecutionPolicy Bypass -File scripts\dev.ps1 [app arguments]
& (Join-Path $PSScriptRoot 'build.ps1') -Config dev -Run @args
exit $LASTEXITCODE
