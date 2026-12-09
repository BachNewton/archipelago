# Engine

Islands and the client use only `include/archipelago/`; everything in `src/` is private.
An island is an `Island` (a 3D world); an `App` is interface only, like the launcher.

- Every island gets the same debug tools: the debug menu on ~ (both stick buttons on a
  controller), holding the engine's options and the island's own, one line each
  (`DebugOptions`); and the stats overlay, styled after three.js's stats panel. The
  overlay shows the app's own share next to the machine's total, and its numbers change
  only twice a second with steady graph scales: the owner found per-frame numbers
  unreadable.
- Physics steps at a fixed rate each island chooses (60 unless it says otherwise).
  Drawing blends between the last two steps and smooths measured frame times, so motion is
  even at any frame rate. `tests/motion_smoothness.cpp` checks this: run it after touching
  the frame loop.
- In the dev build, shaders are read from the build's files rather than embedded, so a
  running island recompiles them when saved; tuning files reload the same way.
- Rendering runs clean under `--validation`; keep it reporting no errors.
- The same scene draws the same way every run: batches go in the order the scene first lists
  them, never by memory address, so `--work`'s counts repeat exactly. Pixel shader runs depend
  on draw order, since a shape drawn behind one already there is skipped before it's shaded.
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
  Hillaire's 2020 method: its light is real light in lux and candela, from the sun and moon
  where the scene puts them; the GPU works out the sky, the light on the ground and the haze
  from them each frame (`atmosphere.slang`), and an exposure that adapts over about a second
  as eyes do, from noon to a dark night, settling at once on an island's first frame so a
  single headless frame is right. Highlights roll off with Khronos' PBR Neutral, which keeps
  colors true up to near full brightness: the owner chose it over AgX and ACES for Skerry's
  sunsets. Dark scenes are seen as by night vision, colors fading to a cool grey. A night has
  a few times the real sky's own glow, so a moonless one still shows the land against the
  horizon.
- `assets::loadModel` reads a model file into meshes and materials. A material is up to three
  pictures (color, normal map, shine) as FBX's Phong shading has them; normal maps need no
  tangents, which the shader works out per pixel, and their green points toward the picture's
  top. A cut-out material's edges are smoothed by multisampling, not blending, so they need no
  sorting.
- `tests/convex_cutting.cpp` checks cutting convex solids: run it after touching `geometry/`.
