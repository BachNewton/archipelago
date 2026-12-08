# Asteroid

A demo of destructible environments: an asteroid floating in empty space, broken by
explosive lasers wherever they hit, its pieces breaking again and again. The owner cares
about the physics and how breaking looks, not about textures or what's inside the rock.

It's done: it does everything the owner set out for it. Anything more is a new idea, not
unfinished work, so it starts from the owner, never as a gap to fill.

- Empty space is taken literally: no gravity, no damping, nothing put to sleep, removed or
  capped. Every motion is the physics'.
- How it breaks is decided at the moment of each hit, never ahead of time: the owner thinks
  of it as rough sculpting. Every piece is convex parts that don't overlap, which is also how
  its physics sees it, so what's drawn is exactly what collides, what a laser hits, and what
  weighs.
- How a blast breaks rock comes out of two physical values, never out of counts or speeds set
  by hand: the owner wants breaking to emerge from a rock and an explosion defined well. A
  laser shot lets loose a fixed energy, which thins with distance through the rock; the rock
  breaks out to where it falls to the rock's strength. Pieces are smallest near the hit and
  grow with distance (as distance to the power 5/3, as in rock broken by a sudden blast), and
  fly as fast as a share of the energy left after breaking sends them: small and fast near
  the hit, big and slow at the crater's edge. So one shot craters a big rock and shatters a
  small piece whole. `rock.smallest` is the one value there for performance, not physics: no
  piece comes out smaller, and smaller pieces don't break; a hit only throws them.
- The rock also holds flaws: a few old cracks, flat discs meters across, that each asteroid
  gets at random. A crack gives way once the stress on it beats the rock, and the stress a
  crack feels grows with its size, so a flaw ten times the rock's grain (`rock.grain`, the
  tiny cracks that set its strength) gives way at a tenth of the energy. A blast that only
  craters intact rock can so split a big rock along a flaw nearby. Where one gives way right
  through, the stress the rock has held since its past lets go (`rock.locked_energy`, per
  square meter of crack) and springs the sides apart, slowly for big halves. A flaw that
  doesn't run right through stays a flaw. Pieces keep the flaws that run through them, cut
  down to their own size, so smaller pieces hold smaller flaws.
- The cut itself is by nearest point: points spaced as far apart as the pieces are big make
  the fragments, and a ring of points further out keeps the rest whole. What's left takes the
  fragments' push back, so momentum balances.
- A new asteroid is a rough solid with craters blasted into it by the same breaking, so it's
  different every time.
- Breaking happens on another thread, building the new pieces' physics shapes and meshes
  too; the frame only swaps the bodies, in about a millisecond. A blast cuts only the parts
  it reaches, so a rock's part count grows slowly.
- Fragments are thrown out of the crater, never into the rock: driven inward, they jam
  against it and the physics slows down sharply. The crater is a bowl, widest at its mouth: a
  pocket with an overhanging lip traps fragments wider than its mouth.
- The test cube (`rock.test_cube`) takes the asteroid's shape out of the picture,
  `view.show_breaking` shows every convex part, the flaws as pink rings and the last blast,
  and `rock.seed` makes every rock and break come out the same, so clips of versions compare
  the same moment. `scripts/` holds input scripts for recordings: `first-hit.txt` for one
  shot, `forty-shots.txt` for a stress test.
- The stress test, at 3440x1440 on the iGPU plugged in, headless (physics and drawing one
  after the other, so slower than a window, where they overlap): physics 1.3-1.9 ms, whole
  frames 6.5-8 ms median and 8.6-10 ms for the slowest 1%.
