# Water Lab: plan

What's still ahead, in order, each step ending in something to see; the goals are phase 11 of
`docs/plan.md`. The steps come from research into the best real-time oceans and the physics of
the sea, against what the lab has. Where looking real and looking beautiful call for different
techniques, the step shows both as finished alternatives, side by side, for the owner to pick.

Every effect has levels of detail, by the owner's rule (engine/CLAUDE.md): paid for in full and
looking great right next to the camera, falling away with distance through as many levels as it
takes, to cheap fakes far enough off that no one can tell. Each step shows it up close, in between
and far off.

1. **Breaking you can see.** Foam is what breaking leaves behind; until the break itself shows,
   foam reads as paint. Built and judged in order, each part in a video at a few winds on top of
   the one before, as each looks wrong without the one under it:
   - The break: a main crest steepening to a peak and spilling forward down its front, never
     water curling over; with the sun behind them, thin crests glow with the water's own color,
     before and as they break.
   - The active whitecap: dense, bright, churning foam along a crest's front as it breaks, riding
     with it, leaving the fading lace behind.
   - Spray and spindrift: particles from crests breaking right now, not from old foam: some spray
     from about 8 m/s, spindrift torn off the crests along the wind from Beaufort 8, haze from
     Beaufort 9. Lit from behind they glow toward the sun. A first particle system in the engine,
     on the GPU. Realistic spray barely shows; a beautiful one is sparse, large and backlit. A
     first version waits in git's stash.
2. **Water thrown into the air where a wave strikes rock**: splashes and sheets off a rock face
   and round boulders, from where the shore's water rises fastest against ground standing over it,
   and water pouring back off rock in runnels. It has to pass the owner's test for white water:
   glassy sheets and beads, never snow.
3. **Light, the rest**: the shore and markers reflected (from the screen's own picture, with the
   sky where it runs out), the seabed bent by the surface and seen through the right depth of
   water; stars and the night glow in calm water.

Alternatives to show once the steps above are in, each as finished versions side by side:

- **Foam right next to the camera**, at its nearest level of detail: drawn from a photographed
  sea-foam texture (CC0, Poly Haven or ambientCG), laid by hex tiling, with the bubble lace in
  between and the average far off. The procedural lace reads as carpet or paint up close; a photo
  carries real bubble clusters, thickness and sheen. The owner set it aside for now.
- **Water color**: the real Gulf (dark olive-brown: its dissolved organic matter absorbs blue
  strongly), a clearer green, and a turquoise.
- **Swell**: a second, long and narrow spectrum from its own direction, for rhythm; a pure Baltic
  wind sea has little.
- **Glitter along the wind**: slopes are steeper along the wind than across it (Cox and Munk), so
  the sun's path is narrower and longer; a broader second glint is the beautiful version.
- **Finer distant mesh**, so crests keep their shape farther off at low camera heights.
- **Gusts on the shortest waves only**, as real gusts are; cat's paws then read as dark ruffles
  on glassy water.
