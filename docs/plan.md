# Plan

## Skerry

A demo of water: a shore in the archipelago off Helsinki, about 60°N, facing the open Gulf of
Finland to the south, with the camera orbiting near the waterline as in Sandbox, and waves
coming in on granite and sand. Its rock is the region's grey gneiss and granite, banded with
pink and white veins; its water is the Gulf's, brackish. Real and beautiful in balance. It finds the best balance of look and speed on the iGPU,
holding 30 FPS at the slowest frames, and sees how beautiful it can be on the eGPU.

Decided along the way:

- **Graphics toggles.** One on/off line per feature in the debug menu, all on by default,
  saved separately for each GPU; no presets and no guessing from the GPU. Off falls back to
  the cheaper way or to nothing. It's a tool for debugging and finding the balance, not a
  player's settings screen. The floor counts with the toggles saved for the iGPU.
- **Art.** Found art comes from one source per island so it hangs together: for Skerry, Poly
  Haven (CC0, photo-scanned). Shapes made in code wear its textures.

- **Labs.** Sky, clouds, land and water each get an island of their own, a Tool, to be got right
  alone, then Skerry puts the approved pieces together: in one scene each kept getting in the way
  of judging the others. Each lab has its own reference photos and independent reviews.

Phases, each ending in something to see:

10. **Sky Lab.** A plain grey floor under the open sky, its clock run by hand: the sky, the sun,
    haze and exposure, at every hour, dawn and dusk especially.
11. **Cloud Lab.** Volumetric clouds over the same floor and sky: fair-weather cumulus with lit
    tops and shaded bases, light scattering through their edges, thin wisps higher up, drifting
    and changing through the day, lit by the same sun and casting shadows on the ground. Heavy on
    the GPU, so they come with a cheaper form for the iGPU.
12. **Rock Lab.** The shore's land on its own, on dry ground under a sun that moves, seen close and
    far: granite, pink near the water and lichen-grey above, cracked into slabs; gravel; boulders;
    and its plants: Scots pines on the higher rock, junipers and scrub in sheltered spots, grass in
    the cracks, wildflowers. Its shapes and materials move out of Skerry into a rock kit for rock
    in general, its materials, coloring, cracks and boulders, which Skerry builds its shore from and
    Asteroid its asteroid. Poly Haven's plant models come as glTF, so glTF joins the engine here.
13. **Water Lab.** Water against test shores side by side, since much of getting water right is
    how it meets land: a gentle beach, gravel, a rock slab running in, a steep rock face, boulders
    in the shallows. Waves from an FFT ocean spectrum, so they never repeat; the waterline running
    up the shore and back as each wave arrives; foam where waves break and from the swash; color,
    clarity and reflections.
14. **Skerry, together.** The approved sky, clouds, land and water in one place, with forest on
    the distant islands.
15. **Graphics toggles.** As decided above, and 30 FPS on the iGPU at the slowest frames.
16. **Into the water.** The seabed bent by the surface, the shore reflected in it.
17. **Ray tracing.** Sharper reflections and softer shadows, as toggles on GPUs that have it.

Sound waits; seasons (the date moving on each day, with snow and sea ice: the owner's winter
references show snow capping the boulders, thin plates of ice, and a low sun across them) come after.

## Waiting for a reason

- **Mesh shaders.** As an upgrade on GPUs that have them, once a scene's geometry is what
  holds it back.
- **The moon.** Its path, its phases and the light it gives, as a problem of its own; the sky
  has none until then.

- **Light shafts at the asteroid.** Dust around the asteroid, lit from behind it, would show the
  sunlight as beams, with the asteroid and its broken pieces carving dark shafts of shadow through
  them (volumetric light and shadows): a cool look for Asteroid someday.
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
