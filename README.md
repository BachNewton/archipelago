# The Archipelago

A collection of native 3D games in one desktop app, by Shipwright Studios.

## Building

On Windows, with Visual Studio 2022 (or its Build Tools) and its C++ workload:

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Config release -Run
```

On Linux:

```sh
tools/build.sh release --run
```

The first build takes a while, because it also builds the libraries the app uses.

## Where things are

The engine shared by every game is in `engine/`, each game has a folder in `games/`, and
the app itself is in `client/`. `CLAUDE.md` holds the project's decisions, and `docs/`
holds its plans.
