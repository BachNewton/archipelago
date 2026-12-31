# Engine

Islands and the client use only `include/archipelago/`; everything in `src/` is private.
An island is an `Island`; an `App` is interface only, like the launcher. An app's window is drawn
only when what it shows changes: each pass collects what the interface would draw and compares it
with what was drawn last, and between changes the app waits for input, looking at its own work
(an update downloading, an island quitting) at least ten times a second. The owner found a
launcher that redrew at the display's rate a waste of the GPU for a screen that rarely changes.

- An island has a 3D world unless it says it hasn't (`hasWorld()`), as a tool that's only an
  interface does: then its renderer is interface-only, clearing to the scene's sky color with
  nothing set up for 3D, and the debug menu leaves out the shadow and physics options. It has no
  stats overlay either, by the owner's choice. It keeps everything else an island has: the debug
  menu, tuning, downloads and F5.
- Islands read input through actions. A tool that shows the devices themselves reads them raw
  through `Input::devices()`: keys held and pressed, mouse buttons, motion and wheel, and each
  controller's name, family, face button labels, buttons, raw sticks and triggers, and whether it
  can rumble (`Input::rumble`). Input scripts can play the devices too, so headless runs show them.

- Every island gets the same debug tools: the debug menu on ~ (both stick buttons on a
  controller), holding the engine's options and the island's own, one line each
  (`DebugOptions`); and, in an island with a world, the stats overlay, styled after three.js's
  stats panel. The overlay shows the app's own share next to the machine's total, and its numbers
  change only twice a second with steady graph scales: the owner found per-frame numbers
  unreadable.
- Physics steps at a fixed rate each island chooses (60 unless it says otherwise).
  Drawing blends between the last two steps and smooths measured frame times, so motion is
  even at any frame rate. `tests/motion_smoothness.cpp` checks this: run it after touching
  the frame loop.
- In the dev build, shaders are read from the build's files rather than embedded, so a
  running island recompiles them when saved; tuning files reload the same way.
- On Windows, the programs the app starts (the dev build's rebuilds and shader compiles, islands
  from the launcher, ffmpeg recording a video) get no console window of their own: started by a program with no console to
  see, such as a launcher opened from a shell since closed, each would otherwise open one and take
  the player's focus. An island shares the launcher's console when there's one to see.
- Rendering runs clean under `--validation`; keep it reporting no errors.
- Depth is reversed: 1 at the near plane and 0 at the far one, nearer surfaces passing as
  greater, so it's about as precise at every distance and surfaces tens of kilometers off keep
  their order (a float is finest near 0, which offsets how a perspective crowds its depth toward
  the far plane). The sky is drawn at depth 0. Shadow maps keep their own ordinary depth.
- The same scene draws the same way every run: batches go in the order the scene first lists
  them, never by memory address, so `--work`'s counts repeat exactly. Pixel shader runs depend
  on draw order, since a shape drawn behind one already there is skipped before it's shaded.
- Meshes are copied to the GPU in the first frame that draws them, one buffer each, a mesh without
  bones or colors of its own reading shared ones. Copying takes the CPU a moment per mesh, so an
  island bringing in many at once, as a world streamed in pieces does, prepares them
  (`IslandContext::prepare`) and draws each once it's `ready`: a frame copies prepared meshes only
  until it has copied 2 MB (`Renderer::kUploadBytes`), the meshes it draws included. A mesh neither
  drawn nor prepared for three seconds gives up its copy, so GPU memory follows what's drawn, and
  copies are freed 64 a frame, so a world let go at once doesn't hold a frame up either. When
  frames don't keep pace with the clock, as headless, every mesh is ready at once and copied in the
  frame that draws it, so a picture or recording shows it from its first frame. `--work` also
  counts what the run's frames copied (meshes, bytes, buffers made and freed, in all and the most in
  one frame), and `--real-time` runs headless as in play, every frame drawn and the island's
  background work not waited for, to count it as a window would; those counts vary a little from run
  to run, as the work lands when the machine finishes it.
- An island's downloads are all on disk before it starts: in a window, the files missing from the
  cache download first, on a progress screen of their own that retries every few seconds and
  quits on Escape or Back; headless runs download them and fail at the first error. Each file
  is checked against its SHA-256 before it goes in the cache, where it's named by that hash.
- Animation (`animation/`): a model's skeleton bends its meshes on the GPU, from per-vertex bone
  weights and each frame's bone matrices. `assets::loadClip` reads an animation for a skeleton by
  bone name, taking only turning from the file (bones keep the model's own lengths, so a clip made
  for another character still fits) and the root's movement less the ground it covers and its
  turning about the vertical, which the clip keeps as `travel` and `turn` for the island to move
  and turn the model by.
- Light: the scene is drawn into a picture whose light can be brighter than a screen shows,
  then finished onto the screen. A plain sky (`Sky::Plain`) shows colors as they are, 1 being
  full brightness, as most islands use. An atmosphere (`Sky::Atmosphere`) is Earth's air after
  Hillaire's 2020 method, with what it does to red, green and blue fitted to the same air followed through the
  whole spectrum, so twilight's colors are right: its light is real light in lux and candela, from the sun where the
  scene puts it; the GPU works out the sky, the light on the ground and the haze from it each
  frame (`atmosphere.slang`), and an exposure that adapts over about a second as eyes do, from
  noon to a dark night, settling at once on an island's first frame so a single headless frame
  is right. The exposure is measured from the brighter part of the picture, as eyes look at
  what's lit: at dusk the sky keeps its deep colors and the land under it goes dark. There's no
  moon: the owner set it aside as a problem of its own. Highlights roll off with Khronos' PBR
  Neutral, which keeps colors true up to near full brightness: the owner chose it over AgX and
  ACES for Skerry's sunsets. Its deepening of dark colors dims them without changing their hue or
  saturation, unlike Khronos' own, which turned dusk's near-grey water vivid blue and orange. Dark scenes are seen as by night vision, colors fading to a cool grey, except where
  the light is bright enough to see in color, as a dawn glow is. A night has a few times the
  real sky's own glow, so it still shows the land against the horizon. The sun has glare, as an
  eye sees it (no camera effects such as lens flare): a soft veil that hides its disc, at a share
  of Stiles and Holladay's measured glare so it fades as the air dims the sun, with the fine
  needles of a relaxed eye's lens (Ritschel's "Temporal Glare": patterns worked out at startup
  from a model of the pupil and lens, drifting as the eye does), faint by day and strong in the
  dark.
- Level of detail, the owner's rule for every effect: what's right next to the camera is paid for
  in full and must look great, and detail falls away with distance through as many levels as it
  takes to balance beauty with speed, down to cheap fakes far enough off that no one can tell. An
  effect is judged up close, in between and far off.
- Water (`Scene::water`): a level surface to the horizon, on rings of mesh that follow the
  camera, finest near it. Its waves are worked out on the GPU each frame (`waves.slang`): a
  spectrum of wind waves for the wind and the fetch, the open water it has crossed (JONSWAP, with
  Donelan and Banner's spread of directions), turned by inverse Fourier transforms into three
  repeating patches of unrelated sizes, so no repeat lines up from any height, their points
  moving sideways toward the crests as far as they move up and down, which sharpens them, and, for
  main waves driven hard by the wind or breaking, along the wind by their height, so a crest's front
  is steeper than its back (by as much as measured in a wind-wave tank: none on an open sea, a little
  in a hard wind over a short fetch), held back short of folding the surface over
  itself (which drew lumpy, cauliflower crests). Whitecaps (`Water::whitecaps`) come from the sea's main
  crests, the largest patch's, never from the ripples riding them: where one squeezes past
  breaking, foam builds up in a picture of that patch kept from frame to frame, spreading a
  little and fading where it was born as the crest runs on. The breaking point is set from the
  wind so foam covers the share of sea real whitecaps do (Monahan's measurements, 1% at 10 m/s,
  leveling off near 12% in the strongest winds), times `amount`, at any fetch: the patch's squeeze
  is spread as a bell curve as wide as its slopes, and foam lingers over more of a short-period
  sea, whose crests break again before it fades (fitted by simulating the foam). Foam is drawn by
  revealing a bubble pattern by its amount, with edges a pixel wide: solid when thick, opening into
  a network of film around holes as it thins, standing in slight relief, its average far off; it sends back about half the light, as real foam does, and from
  about 12 m/s is drawn out in streaks along the wind. Bubbles under it light up the water in its
  own color. A first frame grows its foam over several seconds of the waves moving, so a still
  shows it as motion does. The largest is sized to the sea's main waves,
  about 15 of them across (100 to 400 m), and always holds them: in a smaller patch their repeat
  showed from afar. Gusts drift across with the wind as streaks along it, varying the shorter
  waves: ruffled stretches and calmer ones, cat's paws on a calm. The patches are read averaged
  over what each pixel covers, and the spread of slopes the averaging smooths away becomes
  roughness (LEAN mapping), so far water spreads the sun's glints as wide as its waves would, with
  no line where waves give way to roughness; up close, magnified, they're read by a cubic
  B-spline, as straight-line blending between their points showed in the glints as squares. The waves too fine for
  the mesh still hide what's behind them: near the camera two sight lines a pixel are followed, in
  eight steps each, through their heights to where they land, and averaged as they'll look on
  screen (one left the reflections' edges jagged, which anti-aliasing doesn't reach), and farther off the slopes are moved to
  those that can be seen from there (`seenSlope`). Without it far sides of ripples showed, a static
  of dark specks and streaks, worst with a low sun. To check such things, compare with ripples of
  real height, many rays a pixel: more pixels of the same shader repeat its mistakes. It reflects the sky over
  the spread of slopes each pixel covers, not their average alone (Bruneton, Neyret and
  Holzschuch 2010): read at eight tilts toward and away from the camera, four along each of the two sight
  lines, each with its own Fresnel reflectance and weighted by how much of it is seen, facets reflecting below the horizon seeing
  the sea behind them instead, and in it the low sky, so rough far water sits darker than the sky above it with a line between
  them, rather than mirroring the horizon's band. It glints the sun, and absorbs and scatters by color, blending over what was drawn
  beneath it with two outputs (dual-source blending): its own light, added, and how much of the
  bottom still shows, multiplied. A height map of the ground gives its depth everywhere, which
  colors it and fades the short waves in the last 30 cm (the rings read it averaged over the gaps
  between them, so near land the surface doesn't wobble as they follow the camera); the light reaching the bottom loses what
  the surface reflects of a low sun, and in the shallows near the camera the ripples gather and
  spread it, so light moves on the bottom. `Water::waveHeight` says about how high the waves stand.
  `Water::debug` draws it another way (its shape in clay, its height in color, its foam alone, where it breaks) and
  switches each part off, through shaders of their own, so the water as it is costs nothing more. It also picks
  between ways of making white water while the owner chooses one (Water Lab's CLAUDE.md); the Spilling way's
  pictures, mesh and shaders are made only once it's first used.
- Where water meets land (`shore.slang`, `shore_drawn.slang`, `render/shore.cpp`): near land the
  sea's main waves stop being a pattern and become water that flows over the ground, worked out on
  the GPU as shallow water (after Chentanez and Müller 2010) over the height map, so it runs up a
  slope as a thin sheet and drains back, piles into bores where it shoals, swills round boulders and
  comes back off a rock face, each shore different without being told how. An island sets nothing
  up beyond `Water::ground`. It's worked out in two squares of 512 by 512 columns that follow the
  camera, 64 m at 12.5 cm inside 256 m at 50 cm, the fine one held to the coarse one at its edge.
  Offshore (deeper than about twice the waves' height, and not near land) the squares are held to
  the sea's main waves, their height and how much water they carry, and what the land sends back is
  soaked up there; the water drawn is the sea's own there, so the open sea looks the same with or
  without a shore. Held to the water's speed rather than to how much crosses, the squares pumped
  the shallows full; kept as how much crosses rather than its speed, thin water ran away with
  itself. Shallow water alone runs waves too fast in deep water, so the depth a wave feels is the
  one that gives the main waves their true speed, and offshore the speed of the waves it's held to.
  Water carries its own motion along only in the shallows: in water too deep for the waves to break,
  that worked up currents along a rock face that tore holes meters deep. The water's speed has one
  limit whatever the step's length: a limit that loosens with shorter steps ran away at 60 frames a
  second and not at 30, so check a change to it at both, for half a minute at a time.
  What the water leaves is kept in the same squares: foam, born at a bore's front, at the tip of a
  run-up and where water rises against rock, carried by the flow and drawn as lace (a pattern of
  round holes in a film, carried with the water twice over and blended, so it drifts and stretches);
  how long ago ground was under water; and how high the water reached, so a cliff is wet only as
  far up as it was hit. The ground's own shader draws wet ground from those (after Lagarde's wet
  surfaces): darker, and with a film of water shining on it, which a material that soaks
  (`Material::soak`, sand) loses in a second or two and one that sheds (rock) keeps for most of a
  minute. Water under 1.2 cm deep is that film, not water: the water's own look fades in across the
  next 1.2 cm as the ground's film fades out, both from the same numbers, so there's no line
  between them. The surface is carried on level from the water's edge into the dry ground beside
  it, so the waterline falls where it meets the ground, finer than a column. Past the squares, and
  far off, there are formulas in their place: ground wet as high as waves of this height reach, and
  a fringe of foam where the main waves outgrow the depth, coming and going with their crests. The
  squares cost nothing until there's ground shallow enough within them, and their pictures (48 MB)
  are made only then; then each frame steps the fine square two to four times and the coarse one
  once (a step's length follows how fast the waves and the water run). `Water::Debug::shore`
  switches it off. The view of the bottom isn't bent by the surface, and no water is thrown into
  the air where a wave strikes rock: both are still to do.
- Materials are physically based, as glTF describes them: a color picture, a normal map, and a
  surface picture holding occlusion, roughness, metalness and height (glTF's occlusion-
  roughness-metalness picture, with height added in its alpha), lit by GGX (`brdf.slang`),
  with the sky reflected sharply in polished surfaces and blurred in rough ones. Normal maps
  need no tangents, which the shader works out per pixel, and their green points toward the
  picture's top. Height becomes parallax near the camera, so relief stands up and hides what's
  behind it at a slant. A varied material is laid by hex tiling (Mikkelsen's), each hexagon's
  picture shifted and barely turned, its detail level taken from the continuous uv, so a small
  picture laid over a wide area shows no grid; pictures for it should have their broad tones
  flattened out, or the hexagons show as patches. An overlay is one large picture laid once
  over a region of a mesh's uv, for detail that doesn't repeat (cracks, patches of color), its
  alpha a height whose slope tilts the surface. Meshes can carry a color per vertex. A cut-out
  material's edges are smoothed by multisampling, not blending, so they need no sorting.
- Shapes' edges are anti-aliased by multisampling, 4 samples a pixel, which quadruples the
  pictures each frame clears and draws into (227 MB a frame at 3440×1440). An island can start
  without it (`Island::antiAliasing`), as can every island with `--no-anti-aliasing`; the debug
  menu switches it, rebuilding the pictures and pipelines on the spot.
- `assets::loadModel` reads an FBX file into meshes and materials, turning FBX's Phong shine
  into roughness; `assets::loadPicture` reads a PNG or JPEG.
- `tests/convex_cutting.cpp` checks cutting convex solids: run it after touching `geometry/`.
