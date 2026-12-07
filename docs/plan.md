# Plan

## Phase 3: Harbor

**The launcher, and quick turns from a change to playing it.**

### What you'll see

- **The launcher**, the app's home screen: the build's name and its islands, grouped
  as games, demos and tools (for now two demos: the sandbox and a spiral of dominoes),
  chosen with keyboard, mouse or controller. It's an interface only, with no 3D scene.
  Starting an island hides the launcher and opens the island in a window and process
  of its own, in front; quitting it brings the launcher back, in front. An island also runs on its own with
  `--island <slug>`, and a crash in one never takes the launcher down.
- **Quick turns** in the dev build, started with `tools\dev.ps1`:
  - Starting an island rebuilds first, so it always runs the latest code; a build error
    shows in the launcher. F5 in a running island restarts it the same way.
  - Shaders and tuning values (`islands/<slug>/tuning.toml`) reload in the running
    island when saved, with a notice in the corner saying so, or what went wrong.

### Done when

1. You keep the launcher running and move between islands with keyboard and mouse,
   and with a controller.
2. After a code change, F5 (or quitting and starting again) has the change on screen in
   a few seconds; a shader or tuning change shows in under a second.

## Later phases

4. **Setting sail.** Install and self-update with Velopack: an installer on Windows,
   an AppImage on Linux, each build under its own name and icon. You install it, a new version is published, the app shows
   that an update is ready, and one click updates it. The app opens without a console
   window. Releases are published on GitHub, from a public repository, since players
   can't download from a private one.
5. **Cargo.** Each island's assets download the first time it's opened, with
   progress shown, cached afterwards, and refreshed when they change.
6. **Crew.** Multiplayer foundations: host and join on a local network, then over
   the internet by sharing a short room code, with the relay fallback. Two players
   see each other move in a shared scene. Players on different versions are told to
   update rather than failing to connect. The library is chosen here. One finding
   to start from: Valve's relay network, which is what makes GameNetworkingSockets
   just work, is only available to games on Steam. libdatachannel, with
   Cloudflare's free services for finding players and relaying, is the first
   candidate to weigh.
7. **First voyage.** The first real game, chosen then. The engine grows only by what
   that game needs (audio, content).
8. **Advanced rendering.** Ray tracing and mesh shaders, as upgrades on GPUs that
   have them.

