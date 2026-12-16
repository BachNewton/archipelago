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
  isn't ready yet shows a coarser one, never a hole or a hitch. A tile is ready once it's made and
  its mesh is on the GPU, where meshes are copied a few a frame (`IslandContext::prepare`). Only the
  first frame waits, for the nine largest tiles, a few milliseconds' work, so the land is there
  from the start. Tiles are made by threads shared by every world, half the cores, since the
  machine is shared and the frame needs some.
- Every tile shown keeps its mesh on the GPU, out of view too, so turning the camera brings nothing
  new at once; the meshes kept only to be shown again (coarser tiles under finer ones, and the
  unstitched forms of stitched tiles) give up their GPU copies a few seconds after they were last
  drawn.
- The land is natural and Earth-like, judged against real places and photos: not blocks, and not
  alien. It's a surface, a height over each point, made to be looked at: no digging, caves or
  overhangs. The world is endless and flat, not a planet.
- The camera only flies, through the fly camera kit.
- The land reaches as far as the air lets you see from wherever the camera is, so no edge shows
  from any height. The atmosphere's haze sets how far that is: near the ground, land can't be
  picked out past about 160 km; from high up, where the air is thinner, past roughly 300 km.
- The land is a quadtree of square tiles around the camera, each the same 32 by 32 cells, from
  8 m across (0.25 m cells) up to 524 km (16 km cells), the nine largest always under it. A tile
  splits into four while the camera is within `land.detail` of its widths, once all four are made,
  down to the finest size `land.finest` allows; until then it shows itself. Where a tile meets a
  coarser one, its edge is stitched onto the coarser tile's, taking its height, facing and color,
  so the two meet with no step or line. Shallow skirts hang from every edge for the hairline cracks
  the GPU's rounding leaves. Only the tiles in view are drawn, nearest first.
- Everything is drawn from a point that follows the camera, moving whenever the camera gets a
  kilometer from it, so drawing is as precise anywhere as at its middle: fast flight high up covers
  hundreds of kilometers. Tiles keep their true places in the world. The land's formula and the
  tiles' places are worked out in single precision, a few centimeters' rounding at 500 km and a
  quarter of a meter at 4,000 km, finer than even the finest cells out to about 1,000 km.
- The mountains' crests stop at about 300 m apart: finer ones wind across the slopes in every
  direction, like wrinkles once tiles are fine enough to show them. Gullies take their place, from
  160 m apart down to 10 m, carved down the slope of the land without them, each running down the
  one it branches from (Rune Skovbo Johansen's erosion filter, `src/erosion.cpp`, the one file under
  his license, the Mozilla Public License 2.0, which the credits page carries). They're as deep as
  the crests they replace, so they're where those were: on the mountains, none on the lowland. The
  ground shows them too, chosen against grooves in shape alone: darker in the gullies, where water,
  soil and loose stone gather and grass and snow reach further; paler on the dry spurs between,
  bare rock sooner. Working a mountain point out takes the land without gullies five times, for
  its slope and curve, and the gullies' waves: several times the work of a point before, all in
  the tile threads; drawing costs the same.
- Every tile works out the land's every octave and every gully, however far apart its points:
  leaving out a far tile's octaves finer than its cells lowers and flattens distant peaks rather
  than averaging them, since the ridges and the mountains' steepening are worked out from the finer
  noise. Gullies finer than a far tile's points come out as speckle and stair-steps along their
  colors; faded out instead, to their average, the mountains looked as plain as a coarser level of
  detail, which the owner judged worse. Fine detail far off is for drawing per pixel (`plan.md`).
- Level of detail is the lever for speed: `land.detail`, the "Land detail" slider in the debug
  menu, with each setting's cost counted. Triangles grow with its square: at the ultrawide's size,
  the opening view draws 0.45 million at 2, 1.4 million at 4 and 4.8 million at 8. A frame rate
  is a setting of the lever, chosen per GPU, rather than a target fixed ahead. How fine the land
  nearest the camera gets is apart from it: `land.finest`, the "Finest land" choice, from 0.25 m
  between points to 16 m, 2 m unless changed. Each halving adds a ring of tiles around the camera,
  each ring about as many triangles as any other level's, so its cost is small and only near the
  ground: 16 m over a hill at 1720 by 1080, 1.38 million triangles at 8 m, 1.63 million at 2 m and
  1.92 million at 0.25 m, while the opening view, high over the land, draws the same at every
  spacing finer than 4 m. Points closer than 2 m show next to nothing more, since the land's
  formula has little smaller than that: from that hill, 0.25 m changes 713 of 1.86 million pixels
  from what 2 m draws. "Tint tiles by size" (`land.tint_tiles`) colors each tile by its size, to
  see where the detail changes.
- It opens on the same world every time, so versions can be compared; a key, or a controller
  button, makes a new random world. `world.seed` in the tuning picks one, so `--tune world.seed=N`
  shows any world headless; a world shown changes with the file's seed only when that value
  changes, since saving the file applies all its values again. `start.*` opens on a given view
  instead of the overlook, for a headless run to show a chosen spot. A new world is made beside the
  one shown, which stays until the new one's meshes are all on the GPU and its land is as fine as it
  will be out to half each level of detail's reach, rather than waiting for every tile, which flight
  keeps asking for. The world replaced is let go on a thread of its own.
- Debug tools for chasing what the owner sees in play: "Freeze tiles" (F) holds the tiles as they
  are while the camera moves, to tell changes from tiles changing apart from the view moving;
  "Stitch tile edges" off draws unstitched edges with skirts a cell and a half deep, and "Show
  skirts" paints them magenta, so whether something comes from the seams can be seen in play; and
  "Field of view" narrows the view to look closely at something far off.
- `scripts/` holds input scripts for headless views: `new-world.txt` asks for a new world,
  `climb.txt` rises to about 9 km and looks down, `high.txt` rises as far and looks level, and
  `flight.txt` flies over the opening view's mountains, for recording.
