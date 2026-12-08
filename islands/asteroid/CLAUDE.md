# Asteroid

A demo of destructible environments: an asteroid floating in empty space, broken by
explosive lasers wherever they hit, its pieces breaking again and again. The owner cares
about the physics and how breaking looks, not about textures or what's inside the rock.

- Empty space is taken literally: no gravity, no damping, nothing put to sleep, removed or
  capped. Every motion is the physics'.
- How it breaks is decided at the moment of each hit, never ahead of time: the owner thinks
  of it as rough sculpting. The rock is overlapping convex parts, which is also how its
  physics sees it, so what's drawn is exactly what collides and what a laser hits.
- A new asteroid is random every time.
