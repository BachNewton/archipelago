# Water Lab: plan

What's still ahead, in order, each step ending in something to see; the goals are phase 11 of
`docs/plan.md`. The steps come from research into the best real-time oceans and the physics of
the sea, against what the lab has. Where looking real and looking beautiful call for different
techniques, the step shows both as finished alternatives, side by side, for the owner to pick.

1. **The waves' true height.** The spectrum's waves come out √2 too tall (their variance is twice
   the spectrum's), so every sea reads about a Beaufort step rough and light winds glint too
   widely. The shallows cap the waves from the spectrum's own height, not an empirical formula.
2. **Whitecaps, again.** What every source agrees on, and the first try broke:
   - Foam is born from the whole sea's surface (the squeeze of all patches together, or its
     smallest stretch), so it forms on the big crests and not on every ripple; the shortest waves
     only shape it.
   - It spreads and softens as it ages (blurred a little each step), and lasts several seconds.
   - It's drawn by revealing a bubble pattern by its amount, sharp-edged and dense when fresh,
     breaking into shrinking cells as it fades, never as raw white texels; far off it's its
     average (Dupuy and Bruneton's coverage from the filtered squeeze).
   - It's never pure white: about half the light comes back, tinted by the sky, blue-grey in
     shadow, matte on glossy water; under it, a turquoise glow of bubbles that outlasts it.
   - How much there is follows the wind: about 1% of the sea at 10 m/s and 10% at 20 m/s in
     reality (Monahan); a more beautiful sea uses more. Both, side by side.
   - From about 14 m/s (Beaufort 7) foam streaks along the wind.
3. **The sky in rough water.** Far water mirrors the band of sky just above the horizon at full
   reflection, which turned the sea red at dawn and hid the horizon line. Rough water reflects the
   sky averaged over its slopes, with a reflectance averaged over them too (Bruneton, Neyret and
   Holzschuch 2010), and slopes that would see below the horizon see the next wave instead. It
   needs the sky picture in smaller sizes (Sky Lab's plan).
4. **Light through the crests.** With the sun behind them, thin crests glow with the water's own
   color; the cheapest large gain, real and beautiful alike.
5. **Spray and spindrift.** Particles from crests breaking right now, not from old foam: some
   spray from about 8 m/s, spindrift torn off the crests along the wind from Beaufort 8, haze
   from Beaufort 9. Lit from behind they glow toward the sun. A first particle system in the
   engine, on the GPU. Realistic spray barely shows; a beautiful one is sparse, large and backlit.
6. **Water meeting land**: swash and run-up, splashes, foam where waves meet the rock.
7. **Light, the rest**: the shore and markers reflected (from the screen's own picture, with the
   sky where it runs out), the seabed bent by the surface and seen through the right depth of
   water, caustics; stars and the night glow in calm water.

Alternatives to show once the steps above are in, each as finished versions side by side:

- **Water color**: the real Gulf (dark olive-brown: its dissolved organic matter absorbs blue
  strongly), a clearer green, and a turquoise.
- **Swell**: a second, long and narrow spectrum from its own direction, for rhythm; a pure Baltic
  wind sea has little.
- **Glitter along the wind**: slopes are steeper along the wind than across it (Cox and Munk), so
  the sun's path is narrower and longer; a broader second glint is the beautiful version.
- **Finer distant mesh**, so crests keep their shape farther off at low camera heights.
- **Gusts on the shortest waves only**, as real gusts are; cat's paws then read as dark ruffles
  on glassy water.
