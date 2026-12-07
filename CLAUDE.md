# The Archipelago

A native app of 3D games by Shipwright Studios. "The Archipelago" is the name people
see; `archipelago` is the name for everything internal (targets, namespaces, folders,
identifiers).

## Platforms

- Windows and Linux now.
- Android later, to reach Chromebooks through the Play Store. Choose only libraries
  that also support Android.
- Mac would be nice but isn't required.

## Stack

- **Language and build:** C++20, built with CMake, dependencies from vcpkg.
- **Rendering:** Vulkan 1.3, used directly.
- **Shaders:** Slang.
- **Physics:** Jolt.
- **Window, input, controllers, audio:** SDL3.
- **Game and app UI:** RmlUi.
- **Installing and self-updating:** Velopack.
- **Multiplayer:** Valve's GameNetworkingSockets. One player hosts and the others
  join as guests, connecting peer to peer directly, with a relay as fallback.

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
headless way to render a frame to an image, from the start.

## The owner

The owner works at the level of architecture and product and doesn't read
implementation code. Explain choices and tradeoffs in those terms. Work in small
phases, each ending with something the owner can see and try.

## Plan

The current phase and the ones after it: [docs/plan.md](docs/plan.md).
