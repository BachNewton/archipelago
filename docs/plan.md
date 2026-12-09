# Plan

## Skerry

A demo of water: a shore in the archipelago off Helsinki, about 60°N, facing the open Gulf of
Finland to the south, with the camera orbiting near the waterline as in Sandbox, and waves
coming in on granite and sand. Its rock is the region's grey gneiss and granite, banded with
pink and white veins; its water is the Gulf's, brackish, green-brown and murky a few meters down. Real and beautiful in
balance. It finds the best balance of look and speed on the iGPU, holding 30 FPS at the
slowest frames, and sees how beautiful it can be on the eGPU.

Decided along the way:

- **Kits.** A new layer, `kits/`, between the engine and the islands: ready-made building
  blocks some islands want, which an island could equally do its own way. The engine is what
  any island needs to run and what can't be done outside it. A kit uses the engine and other
  kits; islands use the kits they choose; kits never use islands. CMake enforces it.
- **Day and night.** The engine draws the sky and light for any sun position, from noon to
  deep night. A sky clock kit places the sun and moon for a spot on Earth and a moment, and
  runs the clock. Skerry's day lasts 20 minutes, on a date set in tuning, late August by
  default: still summer, with a real dark night.
- **Graphics toggles.** One on/off line per feature in the debug menu, all on by default,
  saved separately for each GPU; no presets and no guessing from the GPU. Off falls back to
  the cheaper way or to nothing. It's a tool for debugging and finding the balance, not a
  player's settings screen. The floor counts with the toggles saved for the iGPU.
- **Art.** Found art comes from one source per island so it hangs together: for Skerry, Poly
  Haven (CC0, photo-scanned). Shapes made in code wear its textures.

Phases, each ending in something to see:

9. **A day on the shore.** Real brightness from noon to night with exposure, a sky drawn for
   the sun's position, the sky clock kit, and an orbit camera kit, which Sandbox uses too. Skerry
   is a granite shoreline made in code with flat water, under a sun moving through an August day.
10. **Water.** Waves, the sky reflected, sun glints, color deepening with depth, and foam
    where it meets the rock.
11. **Graphics toggles.** As decided above, and 30 FPS on the iGPU at the slowest frames.
12. **Into the water.** The seabed seen through the surface, the shore reflected in it, and
    water washing up the rocks and sand.
13. **Found art.** glTF, materials that are rough or polished, and Poly Haven's rocks, pines
    and ground.
14. **Ray tracing.** Sharper reflections and softer shadows, as toggles on GPUs that have it.

Sound waits; seasons (the date moving on each day, with snow and sea ice) come after.

## Credits

A credits page in the launcher: the libraries built into the app and the font, whose licenses
require their notice to ship with it, and each island's art sources. Separate from Skerry, and
due before the next release.

## Waiting for a reason

- **Mesh shaders.** As an upgrade on GPUs that have them, once a scene's geometry is what
  holds it back.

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
