# Input

A tool: the keyboard, the mouse and every connected controller, drawn on screen and lit while
used, with the raw values the engine reads. The owner wants it as a genuinely useful tool and as
the example of what a tool island is: it tries out code rather than looks, as an interface alone,
with no 3D world (`hasWorld()` is false).

- The keyboard is a full-size US one, keys placed by physical position, so on any layout the key
  that lights is the one pressed. A key once pressed keeps a lighter outline, so a run through
  every key shows which never answered. Keys not drawn (an ISO keyboard's extra key, media keys)
  still show by name or code among the last pressed.
- Mouse motion shows as a smoothed speed and direction, not per-frame numbers, which the owner
  finds unreadable.
- Each controller gets a card, named and labeled for its family (A/B/X/Y or the PlayStation
  shapes, LB or L1, View or Create), with the sticks' raw values against the engine's dead zone
  and a mark at half pull on the triggers, where a trigger counts as held. Cards are made anew as
  controllers connect and disconnect; two fit side by side at 1600×900.
- Rumble is tried with the triggers, the left driving the heavy motor and the right the light
  one, so each motor shows on its own and at any strength. It's off until switched on, by
  clicking the card's button or from the debug menu (for a controller alone), so trying the
  triggers doesn't shake the controller unasked.
- Escape and Back quit, as in every island, so they can't be seen held; ~ (both sticks pressed in)
  opens the debug menu, F11 and Alt+Enter go fullscreen, and F5 restarts in the dev build.
- `scripts/busy.txt` plays keys, the mouse and a pretend controller, for checking the look headless.
