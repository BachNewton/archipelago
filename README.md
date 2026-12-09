# The Archipelago

A collection of native 3D games, demos and tools in one desktop app, by Shipwright Studios.

## Installing

On Windows, either paste this into PowerShell, which installs it for you and adds it to the
Start menu:

```powershell
irm https://raw.githubusercontent.com/BachNewton/archipelago/main/scripts/install.ps1 | iex
```

or download `archipelago-win-Setup.exe` (an installer) or `archipelago-win-Portable.zip` (a
folder to unzip and run) from the [latest release](https://github.com/BachNewton/archipelago/releases/latest).
The app isn't signed, so a copy downloaded with a browser shows "Windows protected your PC"
the first time: choose More info, then Run anyway. Either way, the app keeps itself up to date.

## Building

On Windows, with Visual Studio 2022 (or its Build Tools) and its C++ workload:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config release -Run
```

On Linux:

```sh
scripts/build.sh release --run
```

The first build takes a while, because it also builds the libraries the app uses.

To work on them, start the development build, which keeps the launcher open and rebuilds
each one before starting it:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\dev.ps1
```

## Where things are

The engine they share is in `engine/`, each game, demo or tool (an island) has a folder in
`islands/`, the app itself is in `client/`, and the small server on Cloudflare that islands download
their big files from is in `server/`. `CLAUDE.md` holds the decisions, and `docs/`
holds the plan.
