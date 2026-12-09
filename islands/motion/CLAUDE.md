# Motion

A demo of loading 3D models and their animations, made with Adobe Mixamo: a character to move
around a floor. The owner chose the character, Exo Gray.

- Mixamo's files are too big for git: they're in `downloads/` (not in git), listed in
  `downloads.toml`, and downloaded the first time the island opens. After adding or changing
  one, run `node scripts/cargo.mjs motion`.
- Mixamo settings: the character as FBX Binary in T-pose, with its skin; each animation as
  FBX Binary without the skin, with Exo Gray as the chosen character (Mixamo fits animations
  to the character's proportions), at 30 frames a second (Mixamo's own rate) with no keyframe
  reduction. Animations go in `downloads/animations/`.
- Walks and runs keep the ground they cover, without Mixamo's "In Place": the island takes
  that travel out of the hips and makes it his walking and running speed, so his feet keep
  pace with the floor at either.
- The animations are Mixamo's "Male Locomotion Pack" (idle, walking, standard run, jump, strafes
  and 90° turns), with "Walking Backward" ("Backward Walk") and "Running Backward" ("Backwards
  Running"), recorded with the pack's run. A pack's download also holds the character with its
  skin, the same Exo Gray as ours: leave it out.
- The owner is working toward a playable demo: WASD moves him, Space jumps, and every animation
  blends smoothly.
- A jump is three Mixamo animations made to chain ("Jumping Up" Game Blend, "Falling Idle" and
  "Falling To Landing"), with the island deciding the arc and keeping his speed, so one jump works
  from standing, walking or running. The takeoff only tucks his legs; the island lifts him. The
  landing begins high above the floor, legs reaching for it, so coming down it's shown at the
  frame whose hips are at his height, not by time: his feet meet the floor when he does. Landing
  while moving hands straight back to walking or running; standing still, he bends and stands.
- WASD or the left stick moves him relative to the camera. A keyboard walks him, or runs him
  with Shift; a stick walks him at a light push and runs him at a full one. He turns to face his
  way, or, while the right mouse button or LB is held, the camera's: then he steps sideways and
  backward to move. His top speed is the speed of the animations for the way he goes, so he's
  slower backward (1.1 m/s walking, 3.0 running) than forward (1.6 and 4.2).
- Standing blends into walking by his speed, and walking into running. Every walk and run shares
  one step cycle: Mixamo's put each foot down at the same share of the way through, so steps stay
  together while they blend.
- His legs play the one of the four directions nearest his path, turned at the hips onto it, while
  his upper body is turned back to keep facing ahead, and he moves at that animation's speed.
  Directions are never blended at a diagonal: a side step crosses one leg over the other, the
  opposite way to a step backward, so a blend of the two knocks his knees together. Changing
  direction, both play briefly, each turned onto the path.
- Standing still while aiming, he holds his ground until the camera looks more than about 30°
  away, then steps round with the pack's turns on the spot, turning only as fast as they do, at
  one and a half times their pace, so his feet don't slide.
- The pack's own jump goes unused.
- Mixamo's files name their meshes and materials oddly (the suit's mesh is called
  "EXO_BrowsLashes"): go by what each looks like, not its name.
