# Motion

A demo of loading 3D models and their animations, made with Adobe Mixamo: a character
standing on a floor, to orbit around and watch move. The owner chose the character, Exo Gray.

- Mixamo's files are too big for git: they're in `downloads/` (not in git), listed in
  `downloads.toml`, and downloaded the first time the island opens. After adding or changing
  one, run `node tools/cargo.mjs motion`.
- Mixamo settings: the character as FBX Binary in T-pose, with its skin; each animation as
  FBX Binary without the skin, with Exo Gray as the chosen character (Mixamo fits animations
  to the character's proportions), at 30 frames a second (Mixamo's own rate) with no keyframe
  reduction. Animations go in `downloads/animations/`.
- Walks and runs keep the ground they cover, without Mixamo's "In Place": the island takes
  that travel out of the hips and moves the character by it, so his speed always matches
  his feet.
- The animations are Mixamo's "Male Locomotion Pack": idle, walking, standard run, jump,
  strafes and 90° turns. A pack's download also holds the character with its skin, the same
  Exo Gray as ours: leave it out.
- Exo Gray plays one animation at a time, stepped through with Space and Backspace (RB and LB),
  each blending into the next. The ones the owner asked for come first (idle, walking, run and
  jump), the rest by name. The camera follows him and the floor goes with him.
- Mixamo's files name their meshes and materials oddly (the suit's mesh is called
  "EXO_BrowsLashes"): go by what each looks like, not its name.
