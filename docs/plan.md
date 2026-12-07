# Plan

## Phase 1: Laying the keel

**The smallest thing that proves the foundations work together on Windows and Linux.**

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
| **Build** | One CMake and vcpkg setup builds the app from the same source on Windows and Linux, with dependency versions pinned so every build gets the same libraries. |
| **Window** (SDL3) | The window opens, resizes and closes cleanly on both systems. |
| **Input** (SDL3) | Games ask for actions ("orbit the camera", "drop a box"), never for particular keys or buttons. Every action is bound to both keyboard and mouse and a controller, and the player can switch between them mid-play. |
| **Rendering** (Vulkan 1.3) | Boxes drawn with depth and lighting, surviving a window resize, with Vulkan's own error checker reporting nothing. |
| **Shaders** (Slang) | Shaders are compiled to GPU code when the app is built, so the app never ships a shader compiler. |
| **Physics** (Jolt) | The boxes are simulated on worker threads, in step with the rendering. |
| **Layout** | `engine/` is a library; `games/sandbox/` is a throwaway test project; `client/` is the app. The build enforces the dependency rule: a game that tries to use another game, or engine code that tries to use a game, fails to build. |
| **Builds** | A build is defined by a short file naming it and listing its projects. Phase 1 has one build, *The Archipelago*, containing only `sandbox`. |
| **Seeing without looking** | The windowless mode renders a chosen frame to a PNG. Claude uses it to check its own work on both systems. |

### Deliberately left out

The home screen and UI (RmlUi), installing and updating (Velopack), multiplayer,
audio, downloading assets, and ray tracing or mesh shaders.
Each gets its own phase below, so that each phase has one new thing to see.

### Done when

1. On Windows you run the app and see the boxes tumble. You can play it fully with
   keyboard and mouse, and fully with a controller.
2. Claude shows you the same frame rendered windowless on Windows (on the real GPU)
   and on Linux, side by side.
3. The same source builds on both systems with no per-system changes to the game
   code.

### How Linux gets tested

Linux is a first-class platform, but there's no Linux machine with a GPU here.
Day to day, Linux is tested in WSL (Ubuntu 24.04 inside Windows): the app builds
natively there, and the windowless mode renders through Mesa's software Vulkan
driver, which needs no GPU and gives repeatable images. WSL can also open the
window, which checks the window and input code, but its GPU access goes through
Windows, so it isn't a fair test of a real Linux desktop.

For that, at the end of a phase you can boot this same PC from a Linux USB stick,
with nothing installed, and run the app on the real GPU. It costs nothing and
leaves Windows untouched. It's worth doing at least at the end of Phase 1.

### What gets installed on this machine

Visual Studio's C++ build tools, CMake, Ninja, vcpkg and the Vulkan SDK on Windows;
compilers, CMake, Ninja and Mesa's Vulkan drivers in WSL. Each gets recorded in the
machine's setup inventory as it's installed.

## Later phases

2. **Harbor.** The home screen, built with RmlUi: it lists the build's games and
   tools, opens one, and returns home. It is fully usable with a controller alone
   and with keyboard and mouse alone, and its on-screen hints show the buttons of
   whichever the player is using. A second throwaway project proves the list, and
   builds get their own icons.
3. **Setting sail.** Install and self-update with Velopack: an installer on Windows,
   an AppImage on Linux. You install it, a new version is published, the app shows
   that an update is ready, and one click updates it. Releases are published on
   GitHub, from a public repository, since players can't download from a private
   one.
4. **Cargo.** Each game's assets download the first time it's opened, with
   progress shown, cached afterwards, and refreshed when they change.
5. **Crew.** Multiplayer foundations: host and join on a local network, then over
   the internet by sharing a short room code, with the relay fallback. Two players
   see each other move in a shared scene. Players on different versions are told to
   update rather than failing to connect. The library is chosen here. One finding
   to start from: Valve's relay network, which is what makes GameNetworkingSockets
   just work, is only available to games on Steam. libdatachannel, with
   Cloudflare's free services for finding players and relaying, is the first
   candidate to weigh.
6. **First voyage.** The first real game, chosen then. The engine grows only by what
   that game needs (audio, content).
7. **Advanced rendering.** Ray tracing and mesh shaders, as upgrades on GPUs that
   have them.
