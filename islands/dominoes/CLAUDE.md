# Dominoes

A demo: one long physics chain reaction of 1,600 dominoes, knocked over by pushing the
first. The owner finds watching it fall very satisfying; that is the whole point, so the
chain must fall all the way through, and the camera keeps the fall in view.

- The chain spirals out from the middle of a small spiral (the island's original 160
  dominoes), winds in loops along a wide arc, and spirals in to the middle of a larger one.
  The loops' sizes and turns are a table in the code. Parts of the path stay at least 2.8 m
  apart, so a fallen domino never reaches a part other than its own; a change to the
  layout has to keep that, and be checked by rendering the whole fall headless. The fall
  takes about four minutes.
- The camera follows the falling front: the furthest domino tipping, plus how far it has
  tipped, gives a point along the path that moves smoothly, and the camera eases toward it
  (`follow_seconds`, aiming `lead` meters ahead), so it neither jerks nor jumps. It drifts
  slowly around the front by itself, and the player orbits and zooms on top of that: the
  mouse with the right button held, WASD or the arrows, or either stick; the wheel, Q/E or
  the triggers to zoom, out far enough to see the whole chain. Left click, Space or the
  controller's South button push; R or North sets the dominoes up again.
- `push_at_start = true` in `tuning.toml` pushes the first domino as soon as the island
  starts, which is how to render the fall headless: frame 15600 is past the end.
