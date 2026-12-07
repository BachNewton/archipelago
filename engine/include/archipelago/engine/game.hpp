#pragma once

#include <archipelago/engine/debug_options.hpp>
#include <archipelago/input/input.hpp>
#include <archipelago/physics/world.hpp>
#include <archipelago/render/scene.hpp>

#include <memory>
#include <string_view>

namespace archipelago {

// What a game gets from the engine while it runs.
class GameContext {
 public:
  GameContext(physics::World& physics, input::Input& input, DebugOptions& debug)
      : physics_(physics), input_(input), debug_(debug) {}

  physics::World& physics() { return physics_; }
  input::Input& input() { return input_; }
  DebugOptions& debug() { return debug_; }

  void quit() { quitRequested_ = true; }
  bool quitRequested() const { return quitRequested_; }

 private:
  physics::World& physics_;
  input::Input& input_;
  DebugOptions& debug_;
  bool quitRequested_ = false;
};

class Game {
 public:
  virtual ~Game() = default;

  // Called once: declare the game's input actions and debug options, and build its starting world.
  virtual void start(GameContext& context) = 0;
  // Called every frame with the time since the previous one. Physics steps on its own, at a
  // fixed rate, after this.
  virtual void update(GameContext& context, float seconds) = 0;
  // Describe what to draw this frame.
  virtual void draw(GameContext& context, render::Scene& scene) = 0;

  // How many times a second physics steps. Higher rates react sooner and keep fast collisions
  // stable; lower rates cost less. Drawing blends between steps, so motion is even at any rate.
  virtual float physicsStepsPerSecond() const { return 60.0f; }
};

struct ProjectInfo {
  std::string_view slug;
  std::string_view name;
};

// A project as a build lists it: what it's called and how to start it.
struct Project {
  ProjectInfo info;
  std::unique_ptr<Game> (*create)();
};

}  // namespace archipelago
