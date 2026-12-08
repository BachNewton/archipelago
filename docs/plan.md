# Plan

## Next

8. **Cargo.** Assets too big for git, starting with the Mixamo character for the model
   island, are stored in Cloudflare R2 under the hash of their contents, so a changed file
   never replaces one an older copy of the app still expects. Each island's list of its
   files (names, hashes and sizes) is in git, so a commit pins its assets exactly. A tool
   uploads what R2 doesn't have yet, and refuses to take the bucket past 8 GB. The app downloads an island's missing files when it's
   opened, with progress shown, and keeps them; the dev build uses the island's local
   folder when it's there. Downloads come through a Worker in front of R2, the start of the
   Worker that later finds players and keeps games and saves.

## Later phases

9. **Advanced rendering.** Ray tracing and mesh shaders, as upgrades on GPUs that
   have them.

## Waiting for a reason

- **Rough broken faces.** The asteroid's broken faces are flat cuts, the usual look of
  computed fracture and cleaner than real rock. Rougher faces wait until the flat ones
  look too neat.
- **Crew.** Multiplayer foundations: host and join on a local network, then over
  the internet by sharing a short room code, with the relay fallback. Two players
  see each other move in a shared scene. Players on different versions are told to
  update rather than failing to connect. Finding players by room code is a Worker
  with a Durable Object per room, and the relay is Cloudflare's. The library for the
  connections between players is chosen here; libdatachannel is the first candidate, since
  Valve's relay network, which makes GameNetworkingSockets just work, is only for games on
  Steam. It waits until an island needs multiplayer.
- **Turns.** Turn-based multiplayer: a Durable Object per game holds its state and its
  rules, and players connect when it's their turn, from any machine. It waits until an
  island needs it.
- **Saves.** Game state kept on Cloudflare, so it follows a player between machines. Who a
  player is gets decided here: a key the app makes on its first run, or a sign-in. It
  waits until an island needs it.
