#pragma once

#include <archipelago/engine/debug_options.hpp>

#include <string>

namespace archipelago {

// The engine's own settings, changed from the debug menu.
struct EngineSettings {
  bool showStats = true;  // the stats overlay
  bool pausePhysics = false;
  float physicsSpeed = 1.0f;
  bool stepRequested = false;
  bool limitToDisplay = true;
  bool antiAliasing = true;
  bool showShadowArea = false;  // where the sun's shadows are worked out
  bool restartRequested = false;
};

// The engine's section of the debug menu, followed by the start of the island's. An island
// without a world has no stats overlay, anti-aliasing, shadows or physics to show or change.
inline void addEngineOptions(DebugOptions& debug, EngineSettings& settings, const std::string& projectName, bool hasWorld) {
  debug.section("Engine");
  if (hasWorld) debug.toggle("Stats overlay", settings.showStats);
  debug.toggle("Limit frame rate to display", settings.limitToDisplay);
  if (hasWorld) {
    debug.toggle("Anti-aliasing (4x MSAA)", settings.antiAliasing);
    debug.toggle("Show the shadow area", settings.showShadowArea);
    debug.toggle("Pause physics", settings.pausePhysics);
    debug.button("Step physics once", [&settings] { settings.stepRequested = true; });
    debug.slider("Physics speed", settings.physicsSpeed, 0.1f, 2.0f, 0.1f);
  }
#if defined(ARCHIPELAGO_DEV)
  debug.button("Restart with the latest code (F5)", [&settings] { settings.restartRequested = true; });
#endif
  debug.section(projectName);
}

}  // namespace archipelago
