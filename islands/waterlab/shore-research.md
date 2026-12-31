# Where water meets land: the research behind the shore's water

What real shores look like, how others draw them, and why the engine does it as it does (how it
works is in `engine/CLAUDE.md`). Sources are linked where they're used; ideas were taken, no code.

## What a real shore of this kind looks like

Photos of the Baltic and the Finnish archipelago (image searches for small waves on Baltic sand,
smooth granite slabs, boulders in windy weather), and coastal science on the swash
([Coastal Wiki, swash zone dynamics](https://www.coastalwiki.org/wiki/Swash_zone_dynamics)):

- There is no white line. In light wind the edge is a glassy wavelet a hand high with a beaded
  lip, the bottom showing through it. In a hard wind, rows of small spilling bores come in and
  what they leave is thin lace with holes, pulled into strands by the flow.
- The waterline never stands still. A bore collapses at the edge and runs up as a thin sheet with
  a fast tip, then drains back slower and thinner; the next one meets the backwash. How far it
  runs follows the waves and the slope (Stockdon's formula: about 0.4 m up, 5 m along, on a 1 in
  12 slope under 1 m waves).
- Wet ground is the strongest cue from every distance. Wet granite is a dark mirror of the sky;
  wet sand goes dark and loses its shine within seconds as the film soaks in. From a boat the
  shore reads as a dark band over a thin, broken, pale fringe, the whole swash two pixels tall.
- Round rocks: water surges between them, froth with green water showing through, drops flying.

## How others do it

| Technique | Up close | Far off | Cost | Fails how | Fits here? |
|---|---|---|---|---|---|
| Baked breaking-wave sims on artist-drawn wave fronts ([Horizon Forbidden West, Malan 2022](https://advances.realtimerendering.com/s2022/SIGGRAPH2022-Advances-Water-Malan.pdf)) | Curling surf, superb | Good | Years of tools, per-coast authoring | Foam popping; too few triangles; they list beach foam as unsolved | No: ocean surf, and every coast drawn by hand |
| Shore waves from a distance-to-shore field: Gerstner waves along it, sawtooth foam, sand wetted by the same phase ([War Thunder, Tcheblokov](https://api.sambuz.com/doc/bringing-waveworks-online-ppt-presentation-97773); [Crest's spline waves](https://crest.readthedocs.io/en/stable/user/shallows-and-shorelines.html)) | Regular, plainly periodic | Fine | Tiny | Not tied to the waves arriving; same on sand, slab and cliff | Only as the far-off fake |
| Depth-buffer foam blurred over time ([Sea of Thieves](https://history.siggraph.org/wp-content/uploads/2022/09/2018-Talks-Ang_The-Technical-Art-of-Sea-of-Thieves.pdf)) | A soft rim | Fine | Tiny | Is the painted line we have | No |
| Shallow water equations on a grid, with wetting and drying ([Chentanez and Müller 2010](https://matthias-research.github.io/pages/publications/hfFluid.pdf); a [Godot shoreline asset](https://reboot16.itch.io/godot-rsw) at 5 cm cells with a "ground memory" for wet sand) | Run-up, backwash, bores, flow round rocks, reflection off walls, all unscripted and different per shore | Needs coarser levels, then a fake | A few compute passes over 512² | Waves too fast in deep water; can't throw water upward; overshoot ripples at steep fronts | Yes |
| Shallow water plus dispersive surface waves in one solver ([Jeschke and Wojtan 2023](https://research-explorer.ista.ac.at/download/14240/14725/2023_ACMToG_Jeschke.pdf)) | As above, with wakes | — | 128 diffusion passes a step, RTX 2080 | Replaces the whole sea; flicker at walls from thresholding | No: too heavy, and we keep the FFT sea |
| Procedural waves bent to fit terrain ([Jeschke et al. 2020](https://visualcomputing.ist.ac.at/publications/2020/MPWWBa)) | No run-up or wetting | Good | Precomputed per coast | Nothing drains or pools | No |
| Wet surfaces: darken by porosity, gloss toward water's, dry the gloss faster than the dark ([Lagarde, Water drop 3a](https://seblagarde.wordpress.com/2013/03/19/water-drop-3a-physically-based-wet-surfaces/), [3b](https://seblagarde.wordpress.com/2013/04/14/water-drop-3b-physically-based-wet-surfaces/)) | Right | Right | A few instructions | Needs to know porous from not | Yes |
| Foam and ripples carried by flow, two phases of advected coordinates ([Max and Becker, in Chentanez 2010](https://matthias-research.github.io/pages/publications/hfFluid.pdf); [Vlachos, Portal 2](https://www.advances.realtimerendering.com/s2010/Vlachos-Waterflow(SIGGRAPH%202010%20Advanced%20RealTime%20Rendering%20Course).pdf)) | Lace that streaks as it drains | Average | Small | Pulses if the two phases differ in brightness | Yes |
| Caustics from how the surface focuses light ([Wallace](https://medium.com/@evanwallace/rendering-realtime-caustics-in-webgl-2a99a29a0b2c)) | Light moving on the bottom | Invisible | A few reads | Shimmer if not faded with distance | Yes, in the shallows near the camera |

## What was chosen, and why

1. **A shallow-water simulation of the last stretch before land**, on the GPU, in two squares
   that follow the camera: 64 m at 12.5 cm and 256 m at 50 cm, the fine one taking its edges from
   the coarse one. The ground is the island's own height map, so an island sets up nothing. It is
   the only technique found where the five shores come out different without being told to.
2. **Driven by the sea that's already there.** Offshore the simulation is held to the FFT sea's
   main waves, height and flow, and let go near land; the same holding soaks up what the shore
   sends back, so a rock face in deep water reflects (relaxation zones, as wave tanks in CFD use:
   [Jacobsen et al. 2012](https://orbit.dtu.dk/en/publications/a-wave-generation-toolbox-for-the-opensource-cfd-library-openfoam/)).
   Its depth is the one that gives the sea's main wave its true speed at each depth, which answers
   the "too fast in deep water" failure both shallow-water papers name. Shorter waves and ripples
   ride on top, fading as the water thins.
3. **What the water leaves, remembered in the same squares**: foam born where a bore breaks or
   water piles against rock and carried by the flow; how recently each bit of ground was under
   water; how high the water reached, so a cliff is wet only as far up as it was hit.
4. **Drawn on the ground itself**: the ground's shader darkens and glosses wet ground after
   Lagarde, sand soaking fast and rock holding a mirror film, so wetness sits on the real geometry.
   The water's edge thins to nothing over it, with flowing lace, not a band.
5. **Far off, formulas**: past the squares, a wet band as high as the run-up for the waves, and a
   broken fringe where the main waves outgrow the depth, both steady so nothing shimmers.
6. Not built: caustics in the shallows, and splashes where water strikes rock, which have to pass
   the owner's test for white water, never snow.

## Passed over, and why

- Authored or baked waves: beautiful, but for ocean surf, and each coast would need drawing.
- Distance-field shore waves near the camera: they repeat and ignore the waves arriving. Their idea
  survives as the far fake.
- The full dispersive solver: its own authors' bottleneck is too heavy for the floor.
- Bending the view of the bottom (refraction): needs the scene's picture copied before the water is
  drawn, a change to the renderer's passes that belongs with the plan's step 3. Not attempted.
- Capturing the ground from above each frame instead of using the height map: exact for any
  geometry, but a new rendering pass through shared renderer code; the height map is enough if wet
  ground is drawn on the real surface, where small disagreements don't show.
