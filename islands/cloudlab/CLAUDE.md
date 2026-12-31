# Cloud Lab

A demo: clouds on their own, over a plain grey floor and three plain grey peaks, for getting the
engine's clouds right before other islands switch them on. The owner wants fluffy fair-weather
cumulus first, drawn as a volume, with a cheap version any island can afford and a beautiful one
where fidelity is the point; what will sell them is the color on their undersides at dusk and the
light coming through them. They have to hold up from the ground or a boat, from a summit above
them, and from inside while flying through. Other kinds of cloud and weather are the stretch.
`plan.md` has what's ahead.

- The clouds are the engine's (`Scene::clouds`, `engine/CLAUDE.md`), not a kit: a kit can't reach
  the GPU, and what can't be done outside the engine belongs in it, as water does. Any island
  switches them on with one line. A kit comes later, for weather that changes them over time.
- The place, date and sky are Skerry's and the other labs': off Helsinki, 25 August, through the
  sky clock kit; north is along -z. It opens at 14:00, the sun high and off to one side.
- The floor is Sky Lab's, grey to the horizon. Three peaks stand on it in a row across the opening
  view, further off the taller they are: one that stops short of the clouds' bases (900 m), one
  that ends among the clouds (1,900 m), and one that stands through them (4,800 m). They're plain
  grey cones, fully matte: nothing here is an attempt at rock. They're what shows clouds in front
  of land and land in front of clouds, and the tallest is the summit to look down from.
- The camera flies anywhere (the fly camera kit), kept above the floor and the peaks. 1 to 5
  (D-pad left and right) fly it to the views the clouds are judged from: from the ground; from the
  tallest peak's summit, over the clouds; among the clouds, level, at the height of most clouds'
  middles; from 10 km up, as from an airliner; and from the ground toward the sun, wherever it is.
- The clock and the cloud cover are set by hand, with sliders under the panel at the top left:
  [ and ] (LB and RB) for the clock, - and = (D-pad down and up) for the cover. The clouds drift
  with the wind whether the clock runs or not.
- N (Y on a controller) steps through the noises a cloud's lumps can be made from, while the
  owner chooses one (`Clouds::Noise`, the tuning key `clouds.noise`, 0 to 2): round billows of
  mixed sizes; smooth noise; and smooth noise swollen by billows, the blend the usual recipe
  (Guerrilla's, for Horizon Zero Dawn) builds its clouds from. The panel says which is showing.
  The owner asked what noise is usually suggested and to see how the clouds change with each.
  That recipe whole, where a cloud is a density thinned by noise rather than a surface moved by
  it, isn't among them: on these heaps, without profiles and a cover map tuned for it, it came out
  as blocks, which would have been no fair picture of it.
- The debug menu's Clouds section switches the clouds and the peaks off, hides the panel and hints
  so nothing is drawn over the sky, and sets the bases' height, the layer's thickness, the density
  and the wind; "Clouds' cost" sets the cloud picture's size and the steps. They're tuning keys too
  (`debug.clouds`, `debug.peaks`, `debug.panel`, `clouds.*`, `quality.*`), and `start.view` (1 to
  5) picks the opening view, so a headless run shows any of them with `--tune`.
- Anti-aliasing stays on: the peaks have edges it smooths. The clouds read one sample of the
  scene's depth either way.
- The clouds are judged here alone, against photos of real cumulus: other islands aren't used to
  compare or evaluate them while the lab runs. The owner's reference photos are in
  `out/clouds/refs/` (others' photos, so not in git). By day they show fields of cumulus wider than
  they're tall, each an irregular heap of puffs of several sizes with a crisp, scalloped top; grey
  undersides that are level in the large but soft, uneven and ragged at the rim, never a plane;
  many small clouds among a few large ones; and one small cloud seen from below, frayed into wisps
  all round. At dusk they show towering cumulus lit orange and pink on one side with blue-violet
  shade, and low clouds dark above with their undersides lit gold and red from below.
- The owner's measure for shape: a cloud is an irregular heap, never one smooth dome, and its
  underside is level only in the large, never a plane with a sharp rim, which reads as a disc.
- The owner noticed that the clouds all look built at one height, that no wisp stands alone and
  that every cloud has a least size. A first answer to all three at once (one end of a cloud
  several times as tall as the other, undersides drifting by region, scraps of wisp between the
  clouds) made the clouds worse, by the owner's verdict, and came out again. A next try changes
  one thing, gently, and is shown left and right against the clouds as they are.
- The owner found the clouds too uniform, meaning their shape and their spacing, and their
  bottoms too flat. The answers, each shown left and right and waiting on the owner's verdict
  (`plan.md`): sizes and heights that differ more and clouds that gather; heaps with outlines of
  their own; and undersides that sag, bulge and taper up to the rim.
- A change to one part of a cloud has to leave the rest as it was, or the two halves of a
  comparison show different clouds and nothing can be judged: the first tries at the undersides
  moved the level each heap stands on, which changed every top and outline with it.
- The clouds' shadows on the ground stay off here ("Shadows on the ground" in the debug menu,
  `clouds.shadows`): the owner will judge them on an island with real ground for them to fall on,
  not on this grey floor.
- The debug menu's Sunbeams switch and its "Damp air under them" slider (`clouds.sunbeams`,
  `clouds.haze`) are the versions of sunbeams the owner is choosing between; both are off until
  one is picked.
- The owner compares two versions as one picture, left and right, from the same camera in the
  same light: stepping between separate pictures, or switching in the lab, isn't enough.
- The owner's measure for wisps: their lack is noticeable, and they keep fine detail. Thin sharp
  sheets of noise are the owner's pick, though at times they read as fern frost on glass:
  blurred to cure that they were too fuzzy, and drawn out along the wind into fibres they were
  worse.
