# Kits

Ready-made building blocks some islands want, each a folder here, `kits/<name>/`, with:

- `CMakeLists.txt` calling `archipelago_add_kit(<name> <sources>)`, and
  `archipelago_use_kits(...)` for any kits it builds on;
- its headers in `include/archipelago/kits/`, in the namespace `archipelago::kits`.

An island uses one with `archipelago_use_kits(<name>)` after its `archipelago_add_island`.
A kit is one good way of doing something that an island could equally do its own way; what any
island needs to run, or what can't be done outside the engine, belongs in the engine instead.
A kit uses the engine and other kits, never an island, and the engine never uses a kit.

- `orbit_camera`: a camera circling a point, turned by the mouse, keys or a stick, and zoomed.
- `look_camera`: a camera turning in place, as a person looks around, by the mouse, keys or a
  stick; the island places it, standing still or flying.
- `sky_clock`: the sun and stars for a place on Earth and a moment, with a clock that runs.
