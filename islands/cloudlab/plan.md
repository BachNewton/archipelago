# Cloud Lab: plan

What's still ahead, in order, each step ending in something to see. The goal is clouds any island
can switch on: fluffy fair-weather cumulus first, seen from the ground or a boat, from a summit
above them, and from inside while flying through; the colors under them at dusk and the light
coming through them are what the owner most wants right. Other kinds of cloud and weather are the
stretch.

Where looking real and looking beautiful call for different things, a step shows both as finished
alternatives, side by side from the same view in the same light, for the owner to pick. Every
effect has levels of detail, by the owner's rule (`engine/CLAUDE.md`): judged up close, in between
and far off.

1. **The cumulus's shape.** Judged against the owner's photos (`CLAUDE.md`) from the lab's
   views. Waiting on the owner: which of the three noises the lumps are made from (`CLAUDE.md`);
   and three changes shown left and right, each on top of the last (`out/clouds/variety/`,
   `out/clouds/under/`): sizes, heights and gathering; outlines; and undersides. A copy of the
   shader from before each is in the session's scratch folder only, so a "go back" means taking
   that change out by hand. Still open, each to be tried alone and shown left and right against
   the clouds as they are: bases at heights that differ from cloud to cloud; wisps that stand
   alone, and clouds down to scraps; and the wisps reading as frost on glass at times, which nothing tried so far
   cures without losing what the owner likes in them. Also short of the photos: the dusk photos'
   cumulus tower higher and are crisp to the smallest bump; flying among them there's too little
   fine detail, and looking level from inside the layer the far clouds come out stippled; and
   from 10 km up they're pale and flat without their shadows on the ground. Then a realistic
   field and a storybook one (fewer, larger, rounder) side by side.
2. **Light inside a cloud.** Still ahead: a more vivid set beside the
   realistic one (the dusk photos' orange, pink and violet are stronger than the engine's own
   sunset gives), at noon, at dusk and against the sun; the low sun's gold at 20:00 where the
   photos are orange; and how much of a cloud's light the exposure counts (`Clouds::metered`, a
   quarter for now).
3. **Sunbeams.** They read the clouds' shadow picture but aren't yet the shafts the owner wants: in the engine's clear air they're faint except
   toward the sun, and damp air under the clouds (`Clouds::haze`) mostly pales the view; shown
   as three versions (`out/clouds/beams/`), off until picked. To try for real shafts: more steps
   near the sun's direction, haze that glows only where lit, and the low sun, which the picture
   doesn't follow below about 7 degrees (a fan of rays from the sun's place on screen would).
4. **Motion.** Clouds drifting, growing and dissolving as they go, fast enough to watch in a
   time-lapse; and steady pictures while flying through at speed, each frame building on the last
   so the grain goes and nothing flickers or swims. Judged in videos.
5. **Versions by cost.** A cheap one any island can afford on the iGPU beside what it already
   draws, a middle one, and a beautiful one where clouds are the subject, each one's work counted
   (`--work`, `scripts/shader_cost.py`), then timed on the floor. Far clouds as a cheap fake: a
   picture of the distant sky refreshed over many frames.
6. **Clouds in the rest of the world.** The clouds' shadows on the ground (`Clouds::shadows`) are
   built and stay off: the owner judges them on an island with real ground, not on the lab's grey
   floor. Short of real ones when they are: shade is inky, lit by the sky alone, where a real cloud
   lets a glow through and lights the ground from its sunlit sides; and from high up they stop about
   20 km out, where the ground takes their average (a second, wider picture would carry them on).
   The water reads them in all its light, but no one has yet seen them switched on over water.
   Procedural Generation Lab's land shadows join the same value in `shadowAt` when they're finished,
   and shading the haze is theirs. The ground's light under them (dimmer and greyer as the cover
   grows, the exposure following), the sun's glare dimmed behind a cloud, and clouds in the sky that
   water and polished surfaces reflect. Water reads the sky at eight tilts a pixel, so reflections
   want a small picture of the sky with the clouds in it and smaller blurred copies of it (the first
   step of Sky Lab's plan), never a march per read. Water Lab is making how the water reads the sky
   cheaper, so this is designed with that session once that work is merged. Then Water Lab,
   Procedural Generation Lab and Sky Lab each switch them on. Procedural Generation Lab's land is
   flat out to 300 km, where the layer has curved down with the Earth and would cut into distant
   peaks that should stand clear of it: a layer an island can keep flat, or flat out to a distance
   it sets, is its ask. Its haze is being reworked too (colored by the light reaching the nearby
   air), and the clouds' haze should match it, so land and cloud the same distance off fade alike.
7. **Kinds of cloud and weather.** Thin high cirrus, a low grey overcast, towering cumulus and
   thunderheads; a weather setting that moves between them, as a kit other islands use; then rain
   falling in shafts under a cloud, snow, lightning lighting a cloud from inside, and fog, which
   is cloud at the ground.
