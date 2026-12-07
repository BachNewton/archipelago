# The Archipelago

A native app of 3D games by Shipwright Studios. "The Archipelago" is the name people
see; `archipelago` is the name for everything internal (targets, namespaces, folders,
identifiers).

The games are made for the owner's own enjoyment and interest. Sharing them is done out
of love and passion, not for scale or money: choose what makes the games good, not what
would scale.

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
- **This file is the source of truth.** Claude reads and maintains it. `README.md`
  stays short and general, for people.

## Platforms

The Archipelago makes desktop games.

- **Windows and Linux.** Linux is first-class: the games run natively on it, not
  through a compatibility layer such as Wine or Proton, and nothing Windows-only goes
  into the engine, games or client. Work happens on Windows; Linux is built and tested
  when the owner asks.
- **Mac and Chromebook** are nice to have.

## Hardware and frame rates

The owner's hardware sets the targets:

- **The floor is the integrated GPU**, an AMD Radeon 780M. Every game runs on it.
- **An NVIDIA RTX 4070 external GPU** is connected some of the time, for more
  performance. The app uses it whenever it's there.
- **The main display is an ultrawide monitor**, 3440×1440 at up to 100 Hz.
- **The machine is shared.** Other work can take CPU and GPU time at any moment, so a
  single timing on it proves little. Measure the app's own work where possible (GPU
  timestamps, the app's own share of CPU and GPU), repeat measurements, and check the
  machine's load before trusting a surprising number.

Frame rates:

- **100 FPS** is the ideal: the monitor's highest refresh rate.
- **60 FPS** is the minimum for games that need quick reactions.
- **30 FPS** is the absolute floor, only for games that don't depend on reaction time
  and whose fidelity is worth the lower rate.

A frame rate is met only when every frame meets it, so it's judged by the slowest
frames, never by an average, which hides dips and spikes. At 100 FPS every frame takes
at most 10 ms; at 60, 16.7 ms; at 30, 33.3 ms. Motion is smooth too: things on screen
move evenly from frame to frame, whatever the rate.

## Debug tools

Every game has the same debug tools, built into the engine:

- **The debug menu** opens with ~, or both stick buttons together on a controller. It
  holds the engine's options (stats overlay, frame-rate limit, pausing and slowing
  physics) and each game's own. A game adds an option in one line that points at its
  own variable.
- **The stats overlay** sits in the top-right corner, styled after three.js's stats
  panel: frames per second, each frame's time against the display's budget, GPU use
  and CPU use per core. GPU and CPU show the machine's total and the app's own share,
  and the GPU in use is named under them.

## Physics rate

Physics steps at a fixed rate each game chooses, 60 a second unless it says otherwise.
Higher rates react sooner and keep fast collisions stable; lower ones cost less. Drawing
blends between the last two steps and smooths the measured frame time, so motion is
even at any frame rate. `engine/tests/motion_smoothness.cpp` checks that it stays even.

## Iteration speed

Whether a game is good often shows only when it's played or seen live, so a change must
reach the running app fast. Shaders, tuning values and UI reload while it runs, in under
a second. Game code reloads into the running app in seconds during development, keeping
the game where it was. Restarting the app to see a change is the exception.

## Terms

The words used for the project, in conversation, docs and code alike.

- **The app**: what a player installs and runs. Its own code, the home screen and
  updating, is the **client** (`client/`).
- **Engine**: the code every game shares (`engine/`). Nothing in it is specific to one game.
- **Project**: one entry on the home screen, either a game or a tool. Each has a
  **slug**, its lowercase internal name, which names its folder (`games/sandbox/`).
- **Game**: a project that's played.
- **Tool**: a project on the home screen that isn't a game. Distinct from `tools/`, the
  folder of tooling for developing the app.
- **Build**: the engine plus a chosen set of projects, shipped under its own name and
  icon, and defined by a file in `builds/`. *The Archipelago* is the build with every
  project.
- **Sandbox**: the throwaway test project (`games/sandbox/`).
- **Assets**: a game's content files, such as models, textures and sounds. They
  download the first time the game opens.
- **Action** and **binding**: an action is something a player can do ("drop a box");
  its bindings are the keys, mouse buttons and controller inputs that do it.
- **Host** and **guests**: in multiplayer, the player whose game the others join, and
  the players who join it.
- **Headless render**: running with no window to render one frame to an image.
- **Debug menu** and **stats overlay**: the debug tools every game has (see above).
- **Frame time**: how long one frame takes. 100 FPS is a 10 ms frame time.
- **The floor**: the least that everything must meet: the iGPU for hardware, and a
  game's minimum frame rate for speed.
- **iGPU** and **eGPU**: the Radeon 780M integrated GPU, and the RTX 4070 external GPU.
- **Phase**: one small step of the plan, ending in something the owner can see and try.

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
- **UI:** RmlUi, for the app, the games' interfaces and HUDs, and the debug tools.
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
- `builds/`: one file per build, naming it and listing its projects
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
