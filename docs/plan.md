# Plan

## Phase 1: Laying the keel

**The smallest thing that proves the foundations work together.**

### What you'll see

A window titled *The Archipelago* showing a simple 3D scene: a floor, and a stack of
boxes that topple and tumble under real physics, lit and shaded. You can orbit the
camera and drop more boxes, with keyboard and mouse or with a controller, switching
between them at any moment.

The same program can also run with no window at all: given a scene and a moment in
time, it renders that frame to an image file and exits. Running it twice gives the
same picture.

### What it proves

| Foundation | Proven by |
| --- | --- |
| **Build** | One CMake and vcpkg setup builds the app, with dependency versions pinned so every build gets the same libraries. The same setup builds it natively on Linux. |
| **Window** (SDL3) | The window opens, resizes, goes full size on the ultrawide and closes cleanly. |
| **Input** (SDL3) | Games ask for actions ("orbit the camera", "drop a box"), never for particular keys or buttons. Every action is bound to both keyboard and mouse and a controller, and the player can switch between them mid-play. |
| **Rendering** (Vulkan 1.3) | Boxes drawn with depth and lighting, surviving a window resize, with Vulkan's own error checker reporting nothing. The app uses the RTX 4070 when it's connected and the Radeon 780M otherwise. |
| **Shaders** (Slang) | Shaders are compiled to GPU code when the app is built, so the app never ships a shader compiler. |
| **Physics** (Jolt) | The boxes are simulated on worker threads, in step with the rendering. |
| **Layout** | `engine/` is a library; `games/sandbox/` is a throwaway test project; `client/` is the app. The build enforces the dependency rule: a game that tries to use another game, or engine code that tries to use a game, fails to build. |
| **Builds** | A build is defined by a short file in `builds/` naming it and listing its projects. Phase 1 has one build, *The Archipelago*, containing only `sandbox`. |
| **Seeing without looking** | The headless mode renders a chosen frame to a PNG. Claude uses it to check its own work. |

### Deliberately left out

The home screen and UI (RmlUi), installing and updating (Velopack), multiplayer,
audio, downloading assets, and ray tracing or mesh shaders.
Each gets its own phase below, so that each phase has one new thing to see.

### Done when

1. You run the app and see the boxes tumble. You can play it fully with keyboard and
   mouse, and fully with a controller.
2. It holds 100 FPS full size on the ultrawide, on the iGPU: every frame within 10 ms,
   and the boxes move smoothly.
3. Claude shows you a headless render, and Vulkan's error checker reports
   nothing in either mode.

Linux is built and tested when you ask. Building and headless renders work in WSL;
for the real GPU, this PC can boot from a Linux USB stick without touching Windows.

## Phase 2: Instruments

**Seeing what the app is doing, from inside any game.**

### What you'll see

- **A stats overlay** in the top-right corner, in the style of three.js's stats panel:
  frames per second, each frame's time against the display's budget (late frames show
  in white), GPU use and CPU use per core. GPU and CPU each show the machine's total
  and the app's own share, and the GPU in use is named underneath with how long its
  work for each frame takes.
- **A debug menu** on ~ (both stick buttons on a controller), usable with keyboard,
  mouse or controller. It holds the engine's options (stats overlay, the frame-rate
  limit, pausing, stepping and slowing physics) and the sandbox's (gravity, dropping a
  box, rebuilding the pyramid).

### Done when

1. The overlay and menu work in the sandbox with keyboard and mouse, and with a
   controller, and the menu's hints follow whichever you're using.
2. With the frame-rate limit off, the overlay shows what the iGPU can reach.
3. The motion check passes, and the interface costs well under a millisecond a frame.

## Later phases

3. **Quick turns.** Changes reach the running app in seconds, without restarting it.
   Shaders and tuning values (speeds, sizes, colors, kept in data files the game reads)
   reload the moment they're saved. During development each game is built as its own
   library, so saving a code change rebuilds just that game and swaps it into the
   running app, where the game carries on from where it was. Targets: under a second
   for shaders and values, a few seconds for code.
4. **Harbor.** The home screen, built with RmlUi: it lists the build's games and
   tools, opens one, and returns home. It is fully usable with a controller alone
   and with keyboard and mouse alone, and its on-screen hints show the buttons of
   whichever the player is using. A second throwaway project proves the list, and
   builds get their own icons.
5. **Setting sail.** Install and self-update with Velopack: an installer on Windows,
   an AppImage on Linux. You install it, a new version is published, the app shows
   that an update is ready, and one click updates it. The app opens without a console
   window. Releases are published on GitHub, from a public repository, since players
   can't download from a private one.
6. **Cargo.** Each game's assets download the first time it's opened, with
   progress shown, cached afterwards, and refreshed when they change.
7. **Crew.** Multiplayer foundations: host and join on a local network, then over
   the internet by sharing a short room code, with the relay fallback. Two players
   see each other move in a shared scene. Players on different versions are told to
   update rather than failing to connect. The library is chosen here. One finding
   to start from: Valve's relay network, which is what makes GameNetworkingSockets
   just work, is only available to games on Steam. libdatachannel, with
   Cloudflare's free services for finding players and relaying, is the first
   candidate to weigh.
8. **First voyage.** The first real game, chosen then. The engine grows only by what
   that game needs (audio, content).
9. **Advanced rendering.** Ray tracing and mesh shaders, as upgrades on GPUs that
   have them.
