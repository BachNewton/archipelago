# The Archipelago

A native desktop app of 3D games, demos and tools, by Shipwright Studios. "The
Archipelago" is the name people see; `archipelago` is the name for everything internal.
The owner makes these for their own enjoyment; sharing them is out of love, not for scale
or money. Choose what makes them good, not what would scale.

## The owner

Works at the level of architecture and product and doesn't read implementation code:
explain choices and tradeoffs in those terms. Likes small phases, each ending in
something to see and try. Judges a change by comparing finished versions side by side,
not by tuning: a choice of look or feel comes as a few complete alternatives, shown from
the same view in the same light, and the owner picks one. Live sliders and many options
overwhelm, and small steps hide how far a change has gone.

Doesn't make art: an island's art is either free assets found online or made by Claude,
in code or as files. So the engine reads the formats free assets come in, and art Claude
makes is in a form Claude can write and the owner can judge by seeing it.

## How we work

- Refactor whenever the result is better; how things are is never a reason to keep them.
- Code, comments and docs state the current state, never the change: no "now", "no
  longer" or mention of what was replaced. The why of a change goes in its commit message.
- This file is the source of truth for decisions, and Claude maintains it. Knowledge that
  applies to one area goes in that area's own CLAUDE.md (`engine/`, `client/`,
  `islands/`, and every island has one), not here. Say each thing in one place.
  `README.md` stays short and general, for people.
- Each island keeps its own plan, `islands/<slug>/plan.md`, holding only what's still ahead:
  finished phases come out as they finish, and the file is deleted when the plan is done. Islands
  move ahead side by side, each in its own session. `docs/plan.md` holds what's left of Skerry
  and its labs under the same rule, and nothing new joins it.
- `docs/tabled.md` holds known issues the owner has accepted for now, each with what's
  known and what to try next. An entry goes once it's fixed.

## Terms

- **Island**: one game, demo or tool in the app, in `islands/<slug>/`. The three kinds
  work the same; the kind only says the owner's intent, and an island can change kind. A tool
  tries out code rather than looks, such as input, controllers or sound, usually as an interface
  alone, with no 3D world. "Project" is avoided: it would also mean this whole repo.
- **Kit**: a ready-made building block some islands want, in `kits/<name>/`, such as a camera
  that circles a point. A kit is one good way of doing something that an island could equally do
  its own way; what any island needs to run, or what can't be done outside it, is the engine.
- **Launcher**: the home screen, listing the build's islands.
- **Build**: the engine plus a chosen set of islands, under its own name and icon,
  defined by a file in `builds/`. *The Archipelago* is the build with every island; a
  single island can ship as a build of its own. The owner decides which islands go in.
- **Host** and **guests**: in multiplayer, the player whose island the others join, and
  those who join.
- **The floor**: the least everything must meet (the iGPU, and an island's minimum frame rate).
- **Phase**: one step of a plan.

## Platforms

Desktop only. Windows and Linux are both first-class: native on Linux (never through
Wine or Proton), and nothing Windows-only in the engine, client or islands. Work happens
on Windows; Linux is built and tested only when the owner asks. Mac and Chromebook are
nice to have; mobile isn't a target.

## Hardware and frame rates

- The floor is the integrated GPU, an AMD Radeon 780M. An NVIDIA RTX 4070 eGPU is
  connected only sometimes; the app uses it when it's there.
- The main display is an ultrawide, 3440×1440 at up to 100 Hz.
- 100 FPS is the ideal; 60 the minimum for islands that need quick reactions; 30 the
  floor, only for islands that don't and whose fidelity is worth it. A rate counts only
  if the slowest frames meet it, never on average, and motion must look even.
- The machine is shared, and a GPU's speed drifts with heat and power: timings are noisy, and
  comparing two versions by timing needs a quiet, dedicated machine, which this isn't. So
  performance work compares versions by counting, never by timing, every time, however small the
  change. A frame's cost is how often each shader runs times what each run costs: `--work` counts
  the first, exactly the same every run (draws, triangles, shader runs per pass including compute,
  the bytes of the pictures drawn into, GPU memory, physics bodies), and
  `python scripts/shader_cost.py` the second, compiling each shader for the floor's GPU through AMD's Radeon
  GPU Analyzer (installed in `~/tools/rga`) to count its instructions, memory reads, slow
  arithmetic and registers, with each loop's body to multiply by its passes. What neither counts
  (a branch that skips work only where it isn't needed) is reported as uncounted, not timed.
- Timing (`--time`) is only for learning what an amount of work costs on the floor, or judging an
  island done: then measure the app's own work and repeat measurements. Nothing else may be drawing
  while timing, the owner's own running copy of the app included, which a look beforehand can
  miss: `--time` watches the GPU itself, for a second before and all through its run, and warns
  that its times are not reliable when anything else used it. Such times are thrown away, never
  reported. It also gives each stage's time on the GPU.
- The setup changes: before measuring or judging frame rates, check what it is right now
  (which screen and its refresh rate, whether the eGPU is connected, whether it's on
  battery) rather than assuming the desk. Battery is a sometimes setup, not the floor:
  the iGPU runs much slower on it.

## Input

Every island and every screen is fully playable with keyboard and mouse, and fully with a
controller, designed in from the start.

## Stack

- C++20, CMake, dependencies from vcpkg. C++ because the training data for engines,
  Vulkan and physics is overwhelmingly C++ and those APIs are stable, so what a model
  learned still applies; and Jolt and RmlUi are C++.
- Vulkan 1.3 directly, Slang shaders, Jolt physics, SDL3 (window, input, controllers,
  audio), RmlUi for all UI.
- Velopack for installing and updating: publishing never means sending players anything;
  an installed app sees it's out of date and updates in one click. Its C++ library comes
  from Velopack's releases, not vcpkg.
- 3D models are read in the format they come in, with no conversion step: FBX (what Mixamo
  gives) through ufbx, fetched from its own repository since vcpkg doesn't have it; glTF
  joins when the first island has a glTF file.
- Multiplayer: in real time or turn by turn, usually 2 to 6 players, 15 at most. It must
  just work with no setup and cost nothing to run. In real time, one player hosts and
  others join, peer to peer with a relay fallback; the library is chosen when it's built.
  A turn-based game's state waits on a server between turns, so no player is its host.
- Hosting: the source and the app's releases are on GitHub, public at
  github.com/BachNewton/archipelago, with no license, like most of the owner's public repos.
  Everything else the app reaches online is on Cloudflare's free plan, in one account:
  large assets in R2 (free to download, however often); Workers with Durable Objects for
  finding players by room code, for turn-based games and for saved state; and Cloudflare's
  relay for players who can't connect directly. Its code is TypeScript, the one part not in
  C++, because Workers run JavaScript.
- Cloudflare must never charge the owner anything: a card is on file only because R2 asks
  for one. Workers and Durable Objects stay on the Workers Free plan, where going past a
  limit makes requests fail rather than bill. R2 can bill and has no cap, so its bucket is
  never public (no r2.dev address, no custom domain): players reach it only through our
  Worker, whose free 100,000 requests a day keep reads far under R2's free 10 million a
  month, and only our own upload tool writes to it, keeping it under 8 GB of the free 10.
  An email alert goes out at 8 GB stored and another at the first cent of spend. The relay
  bills past 1,000 GB a month, so it gets its own guard when multiplayer is built.
- Releases are unsigned for now: the first run of a browser-downloaded copy shows
  Windows' warning; updates, fetched by the app itself, never do.

## The app

One executable holds every island's code. The launcher starts each island as its own
process of it and hides until the island quits; `--island <slug>` runs one on its own,
and a build with one island opens it directly. An asset under about 1 MB (a font, an
icon) is in the repo and ships inside the app. A bigger one, like a model and its textures,
stays out of git: it's stored on Cloudflare, and an island downloads its own the first time
it's opened. Git keeps every version of a file forever and every clone carries them all,
which costs nothing for code but adds a big file's whole size each time it changes.

Layout: `engine/` (shared code), `kits/<name>/`, `islands/<slug>/`, `client/` (the app: launcher
and updating), `server/` (the Cloudflare Worker), `builds/`, `scripts/` (development scripts),
`docs/`. Kits use the engine and each other; islands use the engine and the kits they choose; the
engine never uses a kit or an island, nothing uses an island, and islands never use each other.
CMake enforces it.

## Development

- Start a session with `scripts\dev.ps1`: it builds the dev build and opens the launcher,
  which rebuilds before starting each island, so an island always runs the latest code.
  F5 in an island restarts it the same way. Islands run from a copy, so building while
  one runs works.
- A release: raise `version` in `builds/<build>.json`, then `scripts\release.ps1 -Publish`
  builds it, packs it with Velopack (installer, portable zip, update packages) and publishes
  it as a GitHub release, where installed copies find it. Publishing is outward-facing, so it
  needs the owner's go-ahead each time. Commit and push the release's code first, so its tag
  matches it.
- An island's big files go in its `downloads/` folder, which git ignores; `node scripts/cargo.mjs
  <slug>` uploads them to R2 and writes the `downloads.toml` that lists them, which git keeps.
  The dev build uses the folder when it's there, so the island works before any upload.
- Check your own work without the owner looking: `--headless` renders a frame to a PNG
  (`--stats`, `--debug-menu` and `--time` add the overlay, the menu and frame timings, and
  `--work` the frame's work; `--real-time` runs it as in play, not waiting for background work).
  An island with randomness needs a fixed seed through `--tune` for its counts to repeat, as the
  asteroid's `rock.seed` does.
- With the eGPU connected the app draws on it. To draw on the floor's GPU for one run, set
  `VK_LOADER_DRIVERS_DISABLE=*nv*` for that process: the Vulkan loader then leaves NVIDIA's driver
  out. The two GPUs' pictures differ in small ways, so pictures are compared only when drawn on the
  same one, and a shader is looked at on both: they don't agree on everything a shader may do. The
  remainder of a negative number is one such thing, which left a seam in the clouds on the eGPU
  alone.
- When motion is the question, show the owner a video, not stills: `--record <seconds>` writes
  an MP4 (24 FPS by default, through ffmpeg), `--script` plays input from a file by action name,
  and `--tune key=value` overrides tuning, so versions of one moment can be recorded and put
  side by side. An island waits for its background work when `realTime()` is false, so a
  recording is what a player would see.
