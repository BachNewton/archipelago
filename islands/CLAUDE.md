# Islands

Each island is a folder here, `islands/<slug>/`, with:

- `CMakeLists.txt` calling `archipelago_add_island(<slug> <sources>)`;
- one `ARCHIPELAGO_ISLAND(<slug>, "Name", Game|Demo|Tool, Type)` in its sources;
- optionally `tuning.toml`, for values to adjust without touching code;
- optionally `downloads/` and `downloads.toml`, for files too big for git (see the root
  `CLAUDE.md`), which the island reaches through `context.cargo()`;
- `credits.toml`, if any of its art was made by others: an `[[art]]` for each artist, with who
  it's `by`, what they `made` and where it's from, what it `became` in the island, and its
  `license` in brief. The launcher's credits page shows it, built into the app.
- its own `CLAUDE.md`: its kind and the owner's intent for it, and what the code doesn't say;
- `plan.md` while it has work ahead (see the root `CLAUDE.md`).

Anti-aliasing (4x MSAA) is on unless an island says otherwise (`Island::antiAliasing`). It
shows on objects, so an island that draws them keeps it, its cost counted (`--work` gives the
picture memory it quadruples) when weighing whether the scene is worth it; one with nothing but
sky and ground turns it off, as Sky Lab does, since there it adds nothing to see.

List it in a build's file in `builds/` to put it in the app. Every island quits on Escape
and on a controller's Back button, and back in the launcher.
