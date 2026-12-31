# Water Lab

A demo: water on its own against plain test shores, for getting the engine's water right before
Skerry puts it together with sky, clouds and land. The owner chose to develop Skerry's water in a
lab of its own; `docs/plan.md` has its goals (phase 11): water any island can use, its target
the Baltic near Helsinki, every feature a graphics toggle with its cost counted.

- The place, date and sky are Skerry's and Sky Lab's: off Helsinki, 25 August, through the sky
  clock kit, the coast facing the open sea to the southwest (`place.sea_azimuth`) so the sun sets
  over the water. It opens at 13:00, the sun high.
- It opens on the open sea, deep everywhere, with no land: the owner wants the waves judged on
  their own, without what the water does near ground. The debug menu's "Land" (`debug.land`)
  brings the shores back. With it off, 1 to 5 look out to sea from the same places.
- The land is one straight coast along x, the sea toward -z, with five test shores side by side, each about 50
  m wide and blending into the next: a gentle slope (1 in 12), a rock slab (17°), a rock face (a
  4 m wall into 8 m of water), a shelf 60 cm under ending 18 m out in a drop-off, and boulders in
  the shallows. They're plain grey, untextured and fully matte, Sky Lab's floor grey: flat planes,
  and boulders that are smooth ovals (a sheen caught a low sun and glowed up through the shallows). The owner wants nothing here to look like an attempt at rock: how land
  looks is Rock Lab's, and here only the water where it meets land is judged. The coast and seabed run on to
  the horizon both ways, as Sky Lab's floor does, so nothing ends in view. All the land says of
  itself is whether water soaks into it: the gentle slope and the boulders' bed are sand
  (`Material::soak`), a lighter grey so the two tell apart, and the slab, the face, the shelf and
  the boulders are rock. The water reads the ground from a height map with a point every 31 cm.
- Each shore is seen from six places, stepped through with Tab (Start on a controller) or chosen
  in the debug menu (`debug.from`, 0 to 5): over the water, as it opens; standing where the waves
  wash, eyes 1.7 m up, looking down at the water about the feet (on the rock face, from its top);
  crouching by the water, looking along the shore; from mid distance, 40 m off; from a boat's deck
  220 m off, the whole coast across the view; and from above. The shore's water is judged from all
  of them, in stills and in motion, at 4, 13 and 20 m/s, at noon and with a low sun. "Water flowing
  over the shore" in the debug menu (`debug.shore`) switches it off, for comparing. The research
  behind it, with its sources, is in `shore-research.md`.
- Nautical markers stand in the water as on the Gulf (IALA region A): a red port and a green
  starboard spar as a channel's gate, the four cardinal marks in black and yellow, and a round
  yellow buoy with an X. They stand fixed, as taut lines hold them with no swell here, and test
  reflection, a post seen bent through the water, and water meeting an object.
- A tide gauge stands in the foreground of each shore's view, a little right of the middle: a
  white post marked in black every 10 cm, thicker each half meter and meter, red at the calm
  water's level, 3 m above it: nothing else in the lab shows how high the waves stand.
- For scale out at sea, off the rock face: poles 5 m tall and 10 m apart, red and white by the meter
  from the calm water's level, in a row straight out and another across, and a person 1.8 m tall on
  a platform 3 m up. The debug menu's "Scale poles" (`debug.scale`) shows them.
- The camera flies anywhere (the fly camera kit), kept above the ground and the waves, so every
  shore can be seen from any height and angle. 1 to 5 (D-pad left and right) fly it to a view of
  each shore, from where the shores are being seen from.
- The clock and the wind are set by hand, with sliders under the panel at the top left, out of the
  way of the water: [ and ] (LB and RB) for the clock; - and = (D-pad down and up) for the wind's
  speed, from calm to 32 m/s, named on the Beaufort scale; and , and . (X and Y) for the compass
  direction it blows from, which opens off the sea, a little off straight in; and 9 and 0 (B
  stepping through a few) for the fetch, the open water the wind has crossed, from half a km in a
  sound among islands to 200 km, the Gulf's length. The waves move whether the
  clock runs or not.
- The whitecaps are tuning values (`[whitecaps]`): how much foam against the measured share for
  the wind, how fast it fades, how much light it sends back, and the glow of the bubbles under it.
  The lab opens on the engine's realistic set, the owner's pick over a beautiful one (brighter, a
  turquoise glow, softer edges, crests glowing four times as brightly against the sun).
- The debug menu's Water section looks at the water's parts one at a time: a view (Lit; Clay, the
  surface's own shape in matte grey under a low light from upwind and to the side, as bright at any
  hour; Height, blue troughs
  to red crests; Foam, white on black, where the exposure climbs and the sky blows out; Breaking,
  the clay with foam faintly blue and red where a main crest is breaking right now; Wireframe,
  the clay with the edges of its triangles, fading out far away) and
  switches for the main waves, the middle waves, the small ripples, the finest ripples near the camera, the sideways push toward the
  crests, the lean downwind, gusts, breaking crests steepening, the foam left behind, the white
  water on crests breaking right now, its body (the lumpy heap it stands up in) and its clumps
  (particles tumbling down the front; with Spilling white water, its spray). They're tuning keys too (`debug.view` 0 to 5, `debug.main_waves`,
  `debug.middle_waves`, `debug.ripples`, `debug.finest`, `debug.sideways`, `debug.lean`, `debug.gusts`,
  `debug.steepening`, `debug.foam`, `debug.white_water`, `debug.body`, `debug.clumps`, `debug.land`), left out of `tuning.toml` so saving it doesn't reset the
  menu: headless runs set them with `--tune`. The lab opens on what the owner is judging,
  with nothing to set: the boat, on the whole sea, its white water Spilling.
- The boat: standing at a boat's rail on a choppy Baltic day (13 m/s of wind over 100 km of open
  water), eyes 4 m above the calm sea, facing nearly into the wind. The boat heaves, rolls and pitches
  by an amount that follows the waves' height, in their time but not on the very waves drawn. On board
  the camera only looks around, and the side panel is hidden. The debug menu's "On a boat"
  (`debug.boat`) leaves it for the free camera; the one wave is always seen without it.
- Whitecaps are judged on one wave before the whole sea: the debug menu's "One wave, breaking over and
  over" (`debug.one_wave`) puts a single wave, as long as the wind's main ones, in place of them, its
  crest growing, breaking at the same spot and dying away. 1 to 5 look at it from ahead and to one side,
  from the side, from ahead, from behind and from above; `debug.stand_back` (a tuning key, for headless
  runs) stands those views that many times further off and higher, as from a ship's deck. "White water"
  (`debug.whitecap`, 0 to 4) picks between complete ways of making it, for the owner to choose one:
  Pattern, Painted (on the surface), Thick (a layer looked into along each line of sight), Thick with
  spray, and Spilling. The owner's measure: a whitecap only on the surface reads as a decal, and in a
  hard wind white water flies through the air, the wind's alone once it has left the crest: it outruns
  the wave and moves its own way. White water and spray are separate things that together make a
  whitecap, and a whitecap out at sea is a crest spilling, far gentler than the white water of rapids.
- Spilling makes a whitecap of four things (`waves.slang`'s `spillMain` and `moveAirborne`, `water.slang`'s
  `spillVertex`, `spillFragment` and curtains):
  - White water: a crest spills where the surface is squeezed past a breaking point, on the main waves and
    on the shorter ones riding them alike (the two larger patches together), so whitecaps come in every size,
    from a long crest's down to wisps on wavelets, and lie on the crest's front. Nothing is carried along:
    each point of the water turns white as a spilling front reaches it and goes out once the crest has
    passed, and a crest already spilling goes on until it's well short of steep enough to begin. So a
    whitecap comes on small, spreads along its crest and goes out into foam, as one thing. It's worked out
    over three squares about the camera, 64, 256 and 1024 m wide, each a quarter as fine as the one inside
    it (one 64 m square about the one wave), all three the same way. What a square's points are too far
    apart to hold comes back as the share of the water that's breaking, which changes smoothly: asking yes
    or no of each point afresh every frame made the far whitecaps flick on and off. It's drawn as a
    see-through mesh of its own lying on the water: strands and threads of white along a torn pattern,
    drawn out down the front, as thick as there's plenty and thinning to a film at every edge, full of
    fine bubbles, and lit by how the wave and its own lumps face the sun. One even white with a crisp edge
    looks like paint. The pattern belongs to the water, not the crest, and white fades in place over a
    second or so: anything small and white that moves with the crests over open water, or is gone in a
    blink, looks like insects skittering about. Beside the strands, beads of water. From afar it's its
    average, a soft bright streak along the crest.
  - Standing spray: where a long wave's top spills near the camera, ragged see-through curtains
    (`curtainVertex` and `curtainFragment`), upright sheets on lines half a meter apart both ways across the
    water, shown by how squarely they face the camera. From low over the water, sheets lying one above
    another show as stripes; upright ones show as one body with depth.
  - Foam: what the white water leaves stays on the water it was left on while the wave runs on: a thin
    film of fine bubbles in shreds and strings, the water showing through, that goes over some seconds,
    over the glow of the bubbles driven under. `debug.foam` switches it.
  - Spray: drops flung up where a crest is spilling right now, small, round and bright, gone in a moment,
    and from about 9 m/s a mist the wind tears off the white water and carries on ahead of the wave, thin
    enough to see the sea through. `debug.clumps` switches it.
  `debug.spilling` (a tuning key) is how hard the crest spills, times: how high the white water stands and
  how much spray comes off it; 1 is a middling whitecap for the wave.
- What the owner wants of a whitecap near the boat: broken water, see-through, the dark wave and the light
  behind showing through it everywhere but its thick core, thinning to nothing at its edges, which break up
  into fine beads; and each whitecap, near or far, one event that's born small, grows, spreads and thins into
  fading foam. Further off it's the same wave from further away: a thin, ragged, uneven bright line along the
  crest, many at once in very different sizes, short flecks toward the horizon, strings of old foam between.
  What the owner calls snow spray is the look to keep away from: opaque and matte with soft grey shading, a
  puffy plume with a smooth inside and a rounded outline, smoking away at its edge or scattering solid crumbs.
  A layer of mist over the white water reads as that at once, as does white with no gaps in it.
- What real whitecaps look like, for judging any of the ways: a photo from a ship's deck is taken from
  several times further off than the lab's views of the one wave, so the far look (NOAA's photo Wea00816
  on Wikimedia Commons: a bright, solid band along the crest, torn foam and strings behind) is compared
  from `debug.stand_back` 3 or 4, and the close look with videos filmed from yachts and ships among
  breaking seas: a crest breaking toward a yacht (youtu.be/pSNhG9OHuJw, 5 to 6.5 s), a roller passing a
  catamaran (youtu.be/hQ-svmgOxqw, 71 to 73 s), the foam and the bubbles' glow behind crests
  (youtu.be/77ER8KgKHK4, 37 to 40 s). Up close the white is a ragged lip, curtains and tongues of white
  sliding down the front in streaks with glassy, bubble-lit water between them, and torn, mottled foam
  left behind; nothing in it is a soft blob. No drop of spray shows on its own: specks that do read as
  snow or a fire's sparks.
- Anti-aliasing stays on: the markers and boulders have edges it smooths.
- The water is judged here alone: Skerry isn't used to compare or evaluate it while the lab runs.
