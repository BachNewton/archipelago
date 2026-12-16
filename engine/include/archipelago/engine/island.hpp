#pragma once

#include <archipelago/engine/app.hpp>
#include <archipelago/engine/cargo.hpp>
#include <archipelago/engine/debug_options.hpp>
#include <archipelago/engine/tuning.hpp>
#include <archipelago/physics/world.hpp>
#include <archipelago/render/scene.hpp>

#include <functional>
#include <memory>
#include <string_view>

namespace archipelago {

// What an island gets from the engine while it runs: everything an app gets, and its world.
class IslandContext : public AppContext {
 public:
  // How prepare() and ready() reach the renderer.
  struct Meshes {
    std::function<void(const std::shared_ptr<const render::Mesh>&)> prepare;
    std::function<bool(const std::shared_ptr<const render::Mesh>&)> ready;
  };

  IslandContext(AppContext app, physics::World& physics, DebugOptions& debug, Tuning& tuning, const Cargo& cargo,
                bool realTime = true, Meshes meshes = {})
      : AppContext(std::move(app)), physics_(physics), debug_(debug), tuning_(tuning), cargo_(cargo), realTime_(realTime),
        meshes_(std::move(meshes)) {}

  physics::World& physics() { return physics_; }
  DebugOptions& debug() { return debug_; }
  Tuning& tuning() { return tuning_; }
  // The island's downloaded files, all on disk.
  const Cargo& cargo() const { return cargo_; }
  // Whether frames keep pace with the clock. Headless runs don't, so work an island hands to
  // another thread should be waited for there: otherwise it lands frames later than in play, by
  // how fast the machine happens to be, and a recording isn't what a player would see.
  bool realTime() const { return realTime_; }

  // A mesh is copied to the GPU in the first frame that draws it, a moment's work on the CPU for
  // each, so many new ones in one frame, such as the pieces of a world streamed in, would hold that
  // frame up. An island bringing in many prepares them instead, and draws each once it's ready,
  // showing what it showed until then: a frame copies only so many prepared meshes. An ask lasts
  // one frame, so ask each frame for what's still wanted. When frames don't keep pace with the clock
  // (realTime()), every mesh is ready at once, copied in the frame that draws it, so a headless
  // picture or recording shows it from its first frame.
  void prepare(const std::shared_ptr<const render::Mesh>& mesh) {
    if (realTime_ && meshes_.prepare) meshes_.prepare(mesh);
  }
  bool ready(const std::shared_ptr<const render::Mesh>& mesh) const { return !realTime_ || !meshes_.ready || meshes_.ready(mesh); }

 private:
  physics::World& physics_;
  DebugOptions& debug_;
  Tuning& tuning_;
  const Cargo& cargo_;
  bool realTime_;
  Meshes meshes_;
};

class Island {
 public:
  virtual ~Island() = default;

  // Called once: declare the island's input actions, debug options and tuning values, and build its
  // starting world.
  virtual void start(IslandContext& context) = 0;
  // Called every frame with the time since the previous one. Physics steps on its own, at a
  // fixed rate, after this.
  virtual void update(IslandContext& context, float seconds) = 0;
  // Describe what to draw this frame.
  virtual void draw(IslandContext& context, render::Scene& scene) = 0;

  // Whether the island has a 3D world. One that's only an interface, as a tool often is, says
  // no: its documents show over the scene's sky color, the one part of the scene drawn, and
  // nothing is set up for 3D.
  virtual bool hasWorld() const { return true; }

  // How many times a second physics steps. Higher rates react sooner and keep fast collisions
  // stable; lower rates cost less. Drawing blends between steps, so motion is even at any rate.
  virtual float physicsStepsPerSecond() const { return 60.0f; }
  // Whether shapes' edges start anti-aliased (4x MSAA); the debug menu switches it either way.
  // It quadruples the pictures each frame draws into, so an island with no shapes to smooth, only
  // sky and ground, is better without it.
  virtual bool antiAliasing() const { return true; }
};

// What an island is meant to be. The three work the same way; the kind says the intent, and a
// island can change kind as it grows.
enum class IslandKind { Game, Demo, Tool };

struct IslandInfo {
  std::string_view slug;
  std::string_view name;
  IslandKind kind;
};

// An island's files, filled in by the build.
struct IslandFiles {
  std::string_view folder;  // islands/<slug> in development builds, to watch; empty in released ones
  std::string_view tuning;     // the tuning.toml it was built with
  std::string_view downloads;  // the downloads.toml it was built with: the files it downloads
  std::string_view credits;    // the credits.toml it was built with: where its art comes from
};

// An island as a build lists it: what it's called, how to start it, and its files.
struct IslandEntry {
  IslandInfo info;
  std::unique_ptr<Island> (*create)();
  IslandFiles files;
};

}  // namespace archipelago

// Registers an island, once, in one of its source files, outside any namespace. Its kind is
// Island, Demo or Tool:
//
//   ARCHIPELAGO_ISLAND(sandbox, "Sandbox", Demo, archipelago::sandbox::Sandbox)
#define ARCHIPELAGO_ISLAND(slug, name, kind, IslandType)                                                             \
  namespace archipelago::island_files {                                                                            \
  IslandFiles slug();                                                                                              \
  }                                                                                                                 \
  namespace archipelago::islands {                                                                                 \
  IslandEntry slug() {                                                                                                  \
    return {{#slug, name, IslandKind::kind}, [] { return std::unique_ptr<Island>(new IslandType()); },                \
            island_files::slug()};                                                                                 \
  }                                                                                                                 \
  }
