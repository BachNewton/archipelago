# Plan

## Phase 4: Setting sail

**Getting The Archipelago onto a machine, and keeping it up to date in one click.**

### What you'll see

- **A proper Windows program:** its own icon in the window, taskbar and Start menu, no
  console window behind it, and its version shown in the launcher.
- **A release on GitHub** (BachNewton/archipelago), made by one script: the release
  build packed by Velopack into a portable zip (a folder to unzip and run), an
  installer, and the update packages. The portable zip also comes with a one-line
  PowerShell command that downloads and unzips it, which skips Windows' first-run
  warning for unsigned downloads.
- **Updates:** the launcher checks for a newer release when it starts. When there is
  one it says so, and one click downloads it and restarts into it. Updates never show
  Windows' warning, since the app fetches them itself.

Unsigned for now: a copy downloaded with a browser shows Windows' "Windows protected
your PC" warning on its first run. Signing can come later without changing anything else.
Linux's AppImage is built when asked for.

### Done when

1. You get version 0.1.0 from the release, either way, and it runs with its icon.
2. I publish 0.1.1; the launcher shows it's ready; one click and you're on 0.1.1.

## Later phases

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


