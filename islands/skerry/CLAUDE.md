# Skerry

A demo of water, shading and lighting: a shore in the archipelago off Helsinki, the camera circling
a point near the waterline as in Sandbox, through a day and night. The owner made it to explore how
beautiful water can be: finding the best balance of look and speed on the iGPU, holding 30 FPS at
its slowest frames, and seeing how far the eGPU can go. Real and beautiful in balance.
`docs/plan.md` has its phases.

- The place is the archipelago off Helsinki (60.15°N, 24.95°E, clocks at UTC+3 in summer), facing
  the open Gulf of Finland: a wide horizon, with islands scattered rather than crowded. Its rock
  is the region's grey gneiss and granite, banded with pink and white veins, smoothed into domes
  by the ice; its water is the Gulf's, brackish, green-brown and murky a few meters down.
- The shore faces the open sea to the southwest (`place.sea_azimuth`), so in late August the
  sun sets over the water, to the right of where the camera first looks.
- A day lasts 20 minutes, on a date in tuning, late August by default: still summer, with a long
  golden evening and a real dark night with stars. The date doesn't move on; seasons come later.
- The land is made in code (`shore.cpp`): a shoreline that wanders, domes stretched the way the
  ice moved, a sandy cove where the shore bends inland, and islands across the water. The sand is
  a layer of its own that the rock sinks under in the cove and rises through at its edges, so
  rocks poke up through the sand as they do on a beach.
- Found art comes only from Poly Haven (CC0, photo-scanned), so it hangs together; shapes made in
  code wear its textures.
