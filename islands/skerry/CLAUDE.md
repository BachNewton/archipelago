# Skerry

A demo of water, shading and lighting: a shore in the archipelago off Helsinki, the camera circling
a point near the waterline as in Sandbox, through a day and night. The owner made it to explore how
beautiful water can be: finding the best balance of look and speed on the iGPU, holding 30 FPS at
its slowest frames, and seeing how far the eGPU can go. Real and beautiful in balance.
`docs/plan.md` has its phases.

- The owner's reference photos set the target, and agree on: no sand, but rock running straight
  into the water, the gaps filled with rounded cobbles and boulders; smooth whalebacks of granite,
  pink-orange where fresh near the water and grey to black with lichen higher up and on the tops,
  in big patches, split by long straight cracks into slabs that sometimes step down; water clear
  a meter or two down in the shallows, over brown rock and green-brown algae, deep blue further
  out, calm to lightly choppy, with hardly any foam; fair-weather clouds; Scots pines on the
  higher rock, junipers and scrub in sheltered spots, grass in the cracks, wildflowers; distant
  islands low, with dark lines of forest, and bare skerries.
- The place is the archipelago off Helsinki (60.15°N, 24.95°E, clocks at UTC+3 in summer), facing
  the open Gulf of Finland: a wide horizon, with islands scattered rather than crowded. Its rock
  is the region's grey gneiss and granite, banded with pink and white veins, smoothed into domes
  by the ice; its water is the Gulf's, brackish.
- The shore faces the open sea to the southwest (`place.sea_azimuth`), so in late August the
  sun sets over the water, to the right of where the camera first looks.
- A day lasts 20 minutes, on a date in tuning, late August by default: still summer, with a long
  golden evening and a real dark night with stars. The date doesn't move on; seasons come later.
- The land is made in code (`shore.cpp`): a shoreline that wanders, granite domes stretched
  the way the ice moved, slabs stepping down across a few long joints, and an irregular
  network of cracks; a cove where the rock dips into a trough at the waterline, with gravel
  filling it as a gentle slope between the rock arms; chipped, rounded boulders clustered
  along the waterline and out into the shallows; and islands across the water. The rock is
  colored by where it is: fresh pink near the water and lichen-grey in big patches higher up
  and on flat tops, with near-black spots and pale crusts, a dark wet band at the waterline,
  green-brown algae underwater. Around the cove an overlay carries that color and the cracks
  sharply; elsewhere the rock's vertices carry the color. Its noise is gradient noise, turned
  per layer, since value noise cut into patches shows its square grid.
- The pictures are Poly Haven's, greyed (the shore's colors give the hue) and with their broad
  tones flattened, so their hex tiling doesn't show as patches; the rock is kept matte. The
  rock's texture is still to be chosen (Rock slider in the debug menu: `rock_01`,
  `seaside_rock`, `rock_3`); the gravel is `low_tide_rocks`.
- The water is the Gulf's: deep navy offshore, clear a meter or two down in the shallows over
  the stones, absorbing blue (its dissolved peat). The wind blows in from the open sea, 5 m/s
  by default, so the waves come in toward the shore. The textures are listed in
  `downloads.toml` but not yet uploaded to Cloudflare, so only the dev build has them.
- Found art comes only from Poly Haven (CC0, photo-scanned), so it hangs together; shapes made in
  code wear its textures.
