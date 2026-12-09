# Installs The Archipelago's portable copy for the current user, without an installer:
#
#   irm https://raw.githubusercontent.com/BachNewton/archipelago/main/scripts/install.ps1 | iex
#
# It downloads the latest release's portable zip and unpacks it into
# %LOCALAPPDATA%\The Archipelago, adds a Start menu shortcut and starts the app, which then keeps
# itself up to date. Downloaded this way rather than by a browser, Windows doesn't mark the files
# as from the internet, so the unsigned app starts without the "Windows protected your PC"
# warning. Running it again reinstalls the latest version.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'  # the progress bar slows Invoke-WebRequest down a lot

$name = 'The Archipelago'
$folder = Join-Path $env:LOCALAPPDATA $name
$zip = Join-Path $env:TEMP 'archipelago-win-Portable.zip'

Write-Host "Downloading $name..."
Invoke-WebRequest 'https://github.com/BachNewton/archipelago/releases/latest/download/archipelago-win-Portable.zip' -OutFile $zip -UseBasicParsing
Expand-Archive $zip -DestinationPath $folder -Force
Remove-Item $zip

$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut((Join-Path ([Environment]::GetFolderPath('Programs')) "$name.lnk"))
$shortcut.TargetPath = Join-Path $folder "$name.exe"
$shortcut.WorkingDirectory = $folder
$shortcut.Save()

Write-Host "Installed in $folder, with a Start menu shortcut. Starting it..."
Start-Process (Join-Path $folder "$name.exe")
