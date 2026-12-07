#include "runtime/tuning_loader.hpp"

#include <toml++/toml.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace archipelago {

std::string readTuning(const IslandFiles& files) {
  if (!files.folder.empty()) {
    std::ifstream file(std::filesystem::path(files.folder) / "tuning.toml");
    if (file) {
      std::stringstream text;
      text << file.rdbuf();
      return text.str();
    }
  }
  return std::string(files.tuning);
}

std::optional<std::string> applyTuning(const Tuning& tuning, const std::string& text) {
  if (tuning.bindings().empty()) return std::nullopt;
  toml::table table;
  try {
    table = toml::parse(text);
  } catch (const toml::parse_error& error) {
    return std::format("tuning.toml line {}: {}", error.source().begin.line, error.description());
  }
  std::string problems;
  for (const Tuning::Binding& binding : tuning.bindings()) {
    toml::node_view node = table.at_path(binding.key);
    if (!node) continue;  // not in the file: the default stands
    bool ok = std::visit(
        [&](auto* target) {
          using T = std::remove_pointer_t<decltype(target)>;
          if constexpr (std::is_same_v<T, float>) {
            std::optional<double> value = node.value<double>();
            if (value) *target = static_cast<float>(*value);
            return value.has_value();
          } else if constexpr (std::is_same_v<T, bool>) {
            std::optional<bool> value = node.value<bool>();
            if (value) *target = *value;
            return value.has_value();
          } else {
            const toml::array* array = node.as_array();
            if (!array || array->size() != 3) return false;
            glm::vec3 value;
            for (std::size_t i = 0; i < 3; ++i) {
              std::optional<double> component = (*array)[i].value<double>();
              if (!component) return false;
              value[static_cast<int>(i)] = static_cast<float>(*component);
            }
            *target = value;
            return true;
          }
        },
        binding.target);
    if (!ok) problems += (problems.empty() ? "" : ", ") + binding.key;
  }
  if (!problems.empty()) return "tuning.toml has values of the wrong kind: " + problems;
  return std::nullopt;
}

}  // namespace archipelago
