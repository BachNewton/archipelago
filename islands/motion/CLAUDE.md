# Motion

A demo of loading 3D models and their animations, made with Adobe Mixamo: a character
standing on a floor, to orbit around and watch move. The owner chose the character, Exo Gray.

- Mixamo's files are too big for git: they're in `downloads/` (not in git), listed in
  `downloads.toml`, and downloaded the first time the island opens. After adding or changing
  one, run `node tools/cargo.mjs motion`.
- Mixamo settings: the character as FBX Binary in T-pose, with its skin; each animation as
  FBX Binary without the skin, at 30 frames a second with no keyframe reduction, and "In
  Place" ticked for walks and runs, so the island moves the character itself.
- Exo Gray stands in the T-pose the file holds; animating it is next. Mixamo's files name
  their meshes and materials oddly (the suit's mesh is called "EXO_BrowsLashes"): go by what
  each looks like, not its name.
