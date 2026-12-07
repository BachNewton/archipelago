# Plan

## Phase 1: Laying the keel

**The smallest thing that proves the foundations work together on Windows and Linux.**

### What you'll see

A window titled *The Archipelago* showing a simple 3D scene: a floor, and a stack of
boxes that topple and tumble under real physics, lit and shaded. You can orbit the
camera with the mouse or a controller, resize the window, and press a key to drop
more boxes.

The same program can also run with no window at all: given a scene and a moment in
time, it renders that frame to an image file and exits. Running it twice gives the
same picture.

### What it proves

| Foundation | Proven by |
| --- | --- |
| **Build** | One CMake and vcpkg setup builds the app from the same source on Windows and Linux, with dependency versions pinned so every build gets the same libraries. |
| **Window and input** (SDL3) | The window, mouse, keyboard and controller work on both systems. |
| **Rendering** (Vulkan 1.3) | Boxes drawn with depth and lighting, surviving a window resize, with Vulkan's own error checker reporting nothing. |
| **Shaders** (Slang) | Shaders are compiled to GPU code when the app is built, so the app never ships a shader compiler. This also suits Android later. |
| **Physics** (Jolt) | The boxes are simulated on worker threads, in step with the rendering. |
| **Layout** | `engine/` is a library; `games/sandbox/` is a throwaway test project; `client/` is the app. The build enforces the dependency rule: a game that tries to use another game, or engine code that tries to use a game, fails to build. |
| **Builds** | A build is defined by a short file naming it and listing its projects. Phase 1 has one build, *The Archipelago*, containing only `sandbox`. |
| **Seeing without looking** | The windowless mode renders a chosen frame to a PNG. Claude uses it to check its own work on both systems. |

### Deliberately left out

The home screen and UI (RmlUi), installing and updating (Velopack), multiplayer
(GameNetworkingSockets), audio, downloading assets, and ray tracing or mesh shaders.
Each gets its own phase below, so that each phase has one new thing to see.

### Done when

1. On Windows you run the app and see the boxes tumble, and can orbit, resize and
   drop more.
2. Claude shows you the same frame rendered windowless on Windows (on the real GPU)
   and on Linux, side by side.
3. The same source builds on both systems with no per-system changes to the game
   code.

### How Linux gets tested

This machine's Linux is WSL (Ubuntu 24.04 inside Windows). There, the app builds
natively and the windowless mode renders through Mesa's software Vulkan driver,
which needs no GPU and gives repeatable images. WSL can also open the window, but
its GPU access goes through a translation layer, so it isn't a fair test of a real
Linux desktop. See question 4 below.

### What gets installed on this machine

Visual Studio's C++ build tools, CMake, Ninja, vcpkg and the Vulkan SDK on Windows;
compilers, CMake, Ninja and Mesa's Vulkan drivers in WSL. Each gets recorded in the
machine's setup inventory as it's installed.

## Later phases

2. **Harbor.** The home screen, built with RmlUi: it lists the build's games and
   tools, opens one, and returns home. A second throwaway project proves the list,
   and builds get their own icons.
3. **Setting sail.** Install and self-update with Velopack: an installer on Windows,
   an AppImage on Linux. You install it, a new version is published, and the app
   updates itself.
4. **Cargo.** Each game's assets download the first time it's opened, with
   progress shown, cached afterwards, and refreshed when they change.
5. **Crew.** Multiplayer foundations with GameNetworkingSockets: host and join on a
   local network, then over the internet with the relay fallback. Two players see
   each other move in a shared scene.
6. **First voyage.** The first real game, chosen then. The engine grows only by what
   that game needs (audio, controllers, content).
7. **Advanced rendering.** Ray tracing and mesh shaders, as upgrades on GPUs that
   have them.
8. **Android.** The app on Chromebooks through the Play Store.

## Questions for the owner

These came up while checking the decisions against the libraries. None blocks
Phase 1.

1. **The relay fallback means running our own servers.** Valve's relay network is
   only available to games on Steam; the open-source GameNetworkingSockets doesn't
   include it. Direct connections still work, but players need two services we'd
   host: a *signaling* service so players can find each other, and a *TURN relay*
   for when a direct connection fails. Relay support may also require building the
   library with Google's WebRTC code, a large dependency whose Android support needs
   checking. The decision stands; this is what it costs. It matters in Phase 5.
2. **Chromebooks may not have Vulkan 1.3, and won't have ray tracing.** Android on
   Chromebooks reaches the GPU through a virtualization layer, and the Vulkan
   version it exposes varies by device. Google's own guidance for Play Games on PC
   is Vulkan 1.1, and ray tracing and mesh shaders are effectively absent on that
   hardware. My proposal: ray tracing and mesh shaders are always optional upgrades,
   and every game must look right without them. Vulkan 1.3 stays the floor on
   desktop, but the Android phase may need a lower one. If a game is ever designed
   around ray tracing, it couldn't go to Chromebooks.
3. **Velopack isn't in vcpkg.** Its C++ library ships as a ready-built file from its
   own releases, and its packaging tool is separate. My proposal: write a small
   vcpkg recipe for it ourselves, so "all dependencies come from vcpkg" stays true.
   On Android the Play Store does the updating, so Velopack is desktop-only, which is
   fine.
4. **Is there a real Linux machine with a GPU** to try the window on? Without one,
   Linux is proven by the build and the windowless images, not by a person seeing
   the window run on Linux hardware.
5. **Where updates and game assets are hosted** needs deciding by Phase 3. Not
   needed now.
