#pragma once

#include <archipelago/input/input.hpp>

#include <glm/vec2.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace archipelago::input {

// Input played from a file instead of devices, for headless recordings: what a player does, by
// action name, at set times. One instruction a line, from the start of the recording:
//
//   0.0  move 0 1       a 2D action's value per second, held until changed: forward
//   1.0  move 0 0       let go
//   1.2  pointer 0.5 0.5  the cursor, from (0, 0) at the top left to (1, 1) at the bottom right
//   1.5  fire press      a button: held from then on
//   1.6  fire release
//   2.0  zoom 1.5        a 1D action's value per second
//
// Names are the island's own, as it declared its actions; # starts a comment.
class InputScript {
 public:
  // Reads a script; throws with the line at fault if it can't.
  static InputScript read(const std::filesystem::path& path);

  // Sets every action the script names as it stands `time` seconds in, for a frame `seconds`
  // long. Actions it doesn't name stay released and still.
  void apply(Input& input, double time, float seconds);

 private:
  struct Instruction {
    double time;
    std::string action;
    std::vector<std::string> values;
    int line;
  };
  struct Held {
    std::string action;
    bool button = false;
    glm::vec2 rate{0.0f};
  };

  std::vector<Instruction> instructions_;
  std::size_t next_ = 0;
  std::vector<Held> held_;
  std::optional<glm::vec2> pointer_;
  bool checked_ = false;
};

}  // namespace archipelago::input
