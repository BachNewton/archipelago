# Plan

## The asteroid

A tech demo of destructible environments: an asteroid floating in empty space, and
explosive lasers that break it into pieces, whose pieces break again, and again. Nothing
about how it breaks is decided ahead of time: each shot breaks the rock where it hits, by
the size of the blast, like rough sculpting.

How breaking works: when a shot hits, a fracture pattern is made on the spot around the
impact, fine near it and coarser further out, and the rock is cut along it. Whatever
the cuts leave connected stays one piece; everything else flies off however the physics
sends it. Every piece is solid rock in the same way as the asteroid, so a piece hit
again breaks the same way. Space is empty and frictionless: nothing slows the pieces,
nothing removes them, and nothing limits how many there are.

The smallest unit is a size below which a piece no longer breaks. It decides how fine the
destruction goes and how many pieces the iGPU has to carry; it's a tuning value, so we
find the right size by trying it.

Broken faces are flat cuts, the usual look of computed fracture and cleaner than real
rock. Rougher faces come later if the flat ones look too neat.

### Phase 6: Breaking rock

**Every shot breaks the rock where it hits, and every piece can be broken again.**

- A shot cuts the rock around the impact into fragments, fine near it and coarser
  further out, and throws them apart; a big enough blast near a thin part splits the
  rock in two.
- Pieces break the same way, again and again, down to the smallest size.
- The work of cutting stays off the frame, so a shot never makes it stutter.
- **Tuning** in the debug menu: explosion strength and radius, the smallest size. The
  stats overlay shows the number of pieces; we measure how many the iGPU carries at 100
  FPS and pick the smallest size from that.

Done when: you shoot the asteroid apart where you choose, keep breaking the pieces down
to the smallest size, the motion is all physics, and the frame rate holds with the piece
count we measured.

## Later phases

7. **Advanced rendering.** Ray tracing and mesh shaders, as upgrades on GPUs that
   have them.

## Waiting for a reason

- **Cargo.** Each island's assets download the first time it's opened, with progress
  shown, cached afterwards, and refreshed when they change. It waits until an island has
  assets that don't belong in GitHub; until then, assets ship inside the app.
- **Crew.** Multiplayer foundations: host and join on a local network, then over
  the internet by sharing a short room code, with the relay fallback. Two players
  see each other move in a shared scene. Players on different versions are told to
  update rather than failing to connect. The library is chosen here. One finding
  to start from: Valve's relay network, which is what makes GameNetworkingSockets
  just work, is only available to games on Steam. libdatachannel, with
  Cloudflare's free services for finding players and relaying, is the first
  candidate to weigh. It waits until an island needs multiplayer.
