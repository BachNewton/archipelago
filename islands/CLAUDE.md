# Islands

Each island is a folder here, `islands/<slug>/`, with:

- `CMakeLists.txt` calling `archipelago_add_island(<slug> <sources>)`;
- one `ARCHIPELAGO_ISLAND(<slug>, "Name", Game|Demo|Tool, Type)` in its sources;
- optionally `tuning.toml`, for values to adjust without touching code;
- optionally `downloads/` and `downloads.toml`, for files too big for git (see the root
  `CLAUDE.md`), which the island reaches through `context.cargo()`;
- its own `CLAUDE.md`: its kind and the owner's intent for it, and what the code doesn't say.

List it in a build's file in `builds/` to put it in the app. Every island quits on Escape
and on a controller's Back button, and back in the launcher.
