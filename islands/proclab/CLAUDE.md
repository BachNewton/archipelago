# Procedural Generation Lab

A demo of procedural generation: an endless world of Earth-like land, worked out from a seed and
flown over, reaching as far as the air lets you see. The owner's inspirations are Minecraft, No
Man's Sky, Valheim, Deep Rock Galactic, Shadows of Doubt and Astroneer for generated worlds, and
the Minecraft mod Distance Horizons for how far they're seen. It grows one layer at a time, each
adding to how the world is generated, learning about the process along the way (`plan.md`).

- The world is a formula, not a file: every place is worked out from the seed and its position
  alone, so any piece can be made at any distance and any level of detail without making its
  neighbours. The same seed always makes the same world.
- The frame never waits for the world: land is generated in the background, and a piece that
  isn't ready yet shows a coarser one, never a hole or a hitch.
- The land is natural and Earth-like, judged against real places and photos: not blocks, and not
  alien. It's a surface, a height over each point, made to be looked at: no digging, caves or
  overhangs. The world is endless and flat, not a planet.
- The camera only flies, through the fly camera kit.
- The land reaches as far as the air lets you see from wherever the camera is, so no edge shows
  from any height. The atmosphere's haze sets how far that is: near the ground, land can't be
  picked out past about 160 km; from high up, where the air is thinner, past roughly 300 km.
- Level of detail is the lever for speed: how fine the land is near the camera and how quickly it
  coarsens with distance, set in the debug menu, with each setting's cost counted. A frame rate
  is a setting of the lever, chosen per GPU, rather than a target fixed ahead.
- It opens on the same world every time, so versions can be compared; a key, or a controller
  button, makes a new random world. `world.seed` in the tuning picks one, so `--tune world.seed=N`
  shows any world headless.
- `scripts/` holds input scripts for headless views: `new-world.txt` asks for a new world, and
  `climb.txt` rises to about 9 km and looks down.
