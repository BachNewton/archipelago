# Plan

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
