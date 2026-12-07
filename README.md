# The Archipelago

A collection of native 3D games, demos and tools in one desktop app, by Shipwright Studios.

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

To work on them, start the development build, which keeps the launcher open and rebuilds
each one before starting it:

```powershell
powershell -ExecutionPolicy Bypass -File tools\dev.ps1
```

## Where things are

The engine they share is in `engine/`, each game, demo or tool (an island) has a folder in
`islands/`, and the app itself is in `client/`. `CLAUDE.md` holds the decisions, and `docs/`
holds the plan.
