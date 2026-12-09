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
- `assets::loadModel` reads a model file into meshes and materials. A material is up to three
  pictures (color, normal map, shine) as FBX's Phong shading has them; normal maps need no
  tangents, which the shader works out per pixel, and their green points toward the picture's
  top. A cut-out material's edges are smoothed by multisampling, not blending, so they need no
  sorting.
- `tests/convex_cutting.cpp` checks cutting convex solids: run it after touching `geometry/`.
