# The Archipelago

A collection of native 3D desktop games in one app, by Shipwright Studios. It
installs on Windows and Linux, keeps itself up to date, and opens to a home screen
listing its games and tools. Most of the games are multiplayer, in real time or
turn-based. Everything plays fully with keyboard and mouse, and fully with a
controller.

The games share a small engine of our own, written in code with no editor, holding
only what our games need. Going native lets the games use the hardware fully:
modern GPU features, real threads, and no garbage collector.

## Layout

| Folder | What lives there |
| --- | --- |
| `engine/` | Code shared by every game: rendering, physics, input, audio, UI, networking |
| `games/<slug>/` | One folder per game |
| `client/` | The app itself: its home screen, and installing and updating |
| `tools/` | Tooling for building and checking the games |
| `docs/` | Plans and design notes |

Games depend on the engine. The engine never depends on a game, and games never
depend on each other.

## Builds

One executable holds the code of every game in it. A *build* is the engine plus a
chosen set of games and tools, shipped under its own name and icon. The Archipelago
is the build with the whole collection; a single game can also ship as a build of
its own. Each game's assets download the first time it is opened.

## Status

Planning. See [docs/plan.md](docs/plan.md).
