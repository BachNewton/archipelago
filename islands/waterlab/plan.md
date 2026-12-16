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
   foam reads as paint. Judged together, as one event, in a video at a few winds:
   - The active whitecap: dense, bright, churning foam along a crest's front as it breaks, riding
     with it, leaving the fading lace behind.
   - Light through the crests: with the sun behind them, thin crests glow with the water's own
     color, before and as they break.
   - A slight forward lean where a crest breaks, so it spills rather than peaks; never water
     curling over.
   - Spray and spindrift: particles from crests breaking right now, not from old foam: some spray
     from about 8 m/s, spindrift torn off the crests along the wind from Beaufort 8, haze from
     Beaufort 9. Lit from behind they glow toward the sun. A first particle system in the engine,
     on the GPU. Realistic spray barely shows; a beautiful one is sparse, large and backlit.
   - Then the owner picks the realistic or the beautiful whitecaps.
2. **The sky in rough water.** Far water mirrors the band of sky just above the horizon at full
   reflection, which turned the sea red at dawn and hid the horizon line. Rough water reflects the
   sky averaged over its slopes, with a reflectance averaged over them too (Bruneton, Neyret and
   Holzschuch 2010), and slopes that would see below the horizon see the next wave instead. It
   needs the sky picture in smaller sizes (Sky Lab's plan).
3. **Water meeting land**: swash and run-up, splashes, foam where waves meet the rock.
4. **Light, the rest**: the shore and markers reflected (from the screen's own picture, with the
   sky where it runs out), the seabed bent by the surface and seen through the right depth of
   water, caustics; stars and the night glow in calm water.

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
