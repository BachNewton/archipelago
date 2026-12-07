# The Archipelago

A native app of 3D games by Shipwright Studios. "The Archipelago" is the name people
see; `archipelago` is the name for everything internal (targets, namespaces, folders,
identifiers).

## How we work

- **Nothing stays because it exists.** Code, structure and docs change often.
  Refactor whenever the result is better, however much it touches. "That's how it
  is" is never a reason to keep doing something.
- **Write the current state, never the change.** Code, comments and docs read as if
  they had always been this way. A reader with no history must never meet a mention
  of something that isn't there: a "now", a "no longer", an "instead of", a replaced
  library named in passing. Any of those is an edit that leaked into the source.
- **History lives in git.** Why something changed, the intent and the goals behind
  it, are valuable, and they go in commit messages, in full.

## Platforms

The Archipelago makes desktop games.

- **Windows and Linux.** Linux is first-class: the games run natively on it, not
  through a compatibility layer such as Wine or Proton. Every phase builds and runs
  there, and nothing Windows-only goes into the engine, games or client.
- **Mac and Chromebook** are nice to have.

## Input

Every game, and the app itself, is fully playable with keyboard and mouse, and fully
playable with a controller. Both are designed into every game and every screen from
the start, never added afterwards.

## Stack

- **Language and build:** C++20, built with CMake, dependencies from vcpkg.
- **Rendering:** Vulkan 1.3, used directly.
- **Shaders:** Slang.
- **Physics:** Jolt.
- **Window, input, controllers, audio:** SDL3.
- **Game and app UI:** RmlUi.
- **Installing and self-updating:** Velopack. Publishing a new version never means
  sending players anything: an installed app sees that it's out of date and the
  player updates it from inside the app. Velopack's C++ library comes from its own
  releases, not vcpkg.
- **Multiplayer:** real time, usually 2 to 6 players and 15 at most. It must just
  work, with no setup by players, and cost nothing to keep running. One player hosts
  and the others join as guests, connecting peer to peer directly, with a relay as
  fallback. The library is chosen when multiplayer is built, against these needs.
- **Hosting:** whatever gets published (app updates, game assets) lives on GitHub,
  unless it's something GitHub is a poor fit for. Other hosting is chosen when
  that first happens.

C++ over Rust because Jolt, RmlUi and most graphics tooling and reference code are
C++, and GPU code in Rust is mostly unsafe anyway.

## One app, many projects

- One executable holds every game's code.
- Each game's assets download when the game is first opened.
- A *build* is the engine plus a chosen set of projects, under its own name and icon.
  The Archipelago is the build with the whole collection; a single game can ship as a
  build of its own. The owner decides which projects go into which build.

## Layout

- `engine/`: shared code
- `games/<slug>/`: one folder per game
- `client/`: the app, its home screen and updating
- `tools/`: tooling
- `docs/`: plans and design notes

Games depend on the engine. The engine never depends on a game, and games never
depend on each other.

## Seeing what renders

Claude must be able to see what it renders without the owner looking: there is a
headless way to render a frame to an image.

## The owner

The owner works at the level of architecture and product and doesn't read
implementation code. Explain choices and tradeoffs in those terms. Work in small
phases, each ending with something the owner can see and try.

## Plan

The current phase and the ones after it: [docs/plan.md](docs/plan.md).
