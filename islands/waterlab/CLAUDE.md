# Water Lab

A demo: water on its own against plain test shores, for getting the engine's water right before
Skerry puts it together with sky, clouds and land. The owner chose to develop Skerry's water in a
lab of its own; `docs/plan.md` has its goals (phase 11): water any island can use, its target
the Baltic near Helsinki, every feature a graphics toggle with its cost counted.

- The place, date and sky are Skerry's and Sky Lab's: off Helsinki, 25 August, through the sky
  clock kit, the coast facing the open sea to the southwest (`place.sea_azimuth`) so the sun sets
  over the water. It opens at 17:30, the sun low over the sea.
- One straight coast along x, the sea toward -z, with five test shores side by side, each about 50
  m wide and blending into the next: a gentle slope (1 in 12), a rock slab (17°), a rock face (a
  4 m wall into 8 m of water), a shelf 60 cm under ending 18 m out in a drop-off, and boulders in
  the shallows. They're plain grey, untextured and fully matte, Sky Lab's floor grey: flat planes,
  and boulders that are smooth ovals (a sheen caught a low sun and glowed up through the shallows). The owner wants nothing here to look like an attempt at rock: how land
  looks is Rock Lab's, and here only the water where it meets land is judged. The coast and seabed run on to
  the horizon both ways, as Sky Lab's floor does, so nothing ends in view.
- Nautical markers stand in the water as on the Gulf (IALA region A): a red port and a green
  starboard spar as a channel's gate, the four cardinal marks in black and yellow, and a round
  yellow buoy with an X. They stand fixed, as taut lines hold them with no swell here, and test
  reflection, a post seen bent through the water, and water meeting an object.
- A tide gauge stands in the foreground of each shore's view, a little right of the middle: a
  white post marked in black every 10 cm, thicker each half meter and meter, red at the calm
  water's level, 3 m above it: nothing else in the lab shows how high the waves stand.
- The camera flies anywhere (the fly camera kit), kept above the ground and the waves, so every
  shore can be seen from any height and angle. 1 to 5 (D-pad left and right) fly it to a view of
  each shore from over the water; which views to compare from is decided once the owner has seen
  the lab.
- The clock and the wind are set by hand, with sliders under the panel at the top left, out of the
  way of the water: [ and ] (LB and RB) for the clock; - and = (D-pad down and up) for the wind's
  speed, from calm to 32 m/s, named on the Beaufort scale; and , and . (X and Y) for the compass
  direction it blows from, which opens off the sea, a little off straight in; and 9 and 0 (B
  stepping through a few) for the fetch, the open water the wind has crossed, from half a km in a
  sound among islands to 200 km, the Gulf's length, 30 km by default. The waves move whether the
  clock runs or not.
- The whitecaps are tuning values (`[whitecaps]`): how much foam against the measured share for
  the wind, how fast it fades, how much light it sends back, and the glow of the bubbles under it.
  The lab opens on the beautiful set (three times the foam, fading over 6 s, brighter, a
  turquoise glow); the engine's defaults are the realistic set. The owner picks between them once
  breaking and spray can be seen.
- The debug menu's Water section looks at the water's parts one at a time: a view (Lit; Clay, the
  surface's own shape in matte grey under a low light from across the wind; Height, blue troughs
  to red crests; Foam, white on black, where the exposure climbs and the sky blows out) and
  switches for the main waves, the middle waves, the small ripples, the sideways push toward the
  crests, the lean downwind, gusts and foam. They're tuning keys too (`debug.view` 0 to 3,
  `debug.main_waves`, `debug.middle_waves`, `debug.ripples`, `debug.sideways`, `debug.lean`,
  `debug.gusts`, `debug.foam`), left out of `tuning.toml` so saving it doesn't reset the menu:
  headless runs set them with `--tune`.
- Anti-aliasing stays on: the markers and boulders have edges it smooths.
- The water is judged here alone: Skerry isn't used to compare or evaluate it while the lab runs.
