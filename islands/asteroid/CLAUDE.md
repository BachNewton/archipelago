# Asteroid

A demo of destructible environments: an asteroid floating in empty space, broken by
explosive lasers wherever they hit, its pieces breaking again and again. The owner cares
about the physics and how breaking looks, not about textures or what's inside the rock.

- Empty space is taken literally: no gravity, no damping, nothing put to sleep, removed or
  capped. Every motion is the physics'.
- How it breaks is decided at the moment of each hit, never ahead of time: the owner thinks
  of it as rough sculpting. Every piece is convex parts that don't overlap, which is also how
  its physics sees it, so what's drawn is exactly what collides, what a laser hits, and what
  weighs.
- A blast splits the rock by nearest point: points clustered near the hit make the
  fragments, and a ring of points further out keeps the rest whole. Fragments are thrown
  from the blast and what's left takes the push back, so momentum balances. Pieces smaller
  than `rock.smallest` don't break; a hit only throws them.
- A new asteroid is a rough solid with craters blasted into it by the same breaking, so it's
  different every time.
- Breaking happens on another thread, building the new pieces' physics shapes and meshes
  too; the frame only swaps the bodies, in about a millisecond. A blast cuts only the parts
  it reaches, so a rock's part count grows slowly.
- Fragments are thrown out of the crater, never into the rock: driven inward, they jam
  against it and the physics slows down sharply.
- A stress test of 40 blasts on an 8.7 m asteroid leaves about 600 pieces and 2,700 parts. At
  3440x1440 on the iGPU, headless (physics and drawing one after the other, so slower than
  a window, where they overlap): physics 4-6 ms, drawing with shadows about 7 ms.
