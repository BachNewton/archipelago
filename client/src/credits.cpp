#include "credits.hpp"

#include <toml++/toml.hpp>

#include <format>
#include <optional>
#include <stdexcept>

namespace archipelago::credits {
namespace {

toml::table parse(std::string_view text, std::string_view file) {
  try {
    return toml::parse(text, file);
  } catch (const toml::parse_error& error) {
    throw std::runtime_error(std::format("{}: {}", file, error.description()));
  }
}

// The text at `key` in the table, which it must have unless it's optional.
std::string field(const toml::table& table, std::string_view key, std::string_view file, bool optional = false) {
  std::optional<std::string> value = table[key].value<std::string>();
  if (!value && !optional) throw std::runtime_error(std::format("{}: an entry has no {}.", file, key));
  return value.value_or("");
}

// The texts at `key`: an array of them, or one on its own.
std::vector<std::string> texts(const toml::table& table, std::string_view key) {
  std::vector<std::string> list;
  if (const toml::array* array = table[key].as_array()) {
    for (const toml::node& node : *array) {
      if (auto text = node.value<std::string>()) list.push_back(*text);
    }
  } else if (auto text = table[key].value<std::string>()) {
    list.push_back(*text);
  }
  return list;
}

// Calls `visit` with each table of the array `name`, if there is one.
template <typename Visit>
void eachTable(const toml::table& table, std::string_view name, std::string_view file, Visit visit) {
  const toml::array* array = table[name].as_array();
  if (!array) return;
  for (const toml::node& node : *array) {
    const toml::table* item = node.as_table();
    if (!item) throw std::runtime_error(std::format("{}: each [[{}]] is a table.", file, name));
    visit(*item);
  }
}

}  // namespace

std::vector<Entry> load(std::span<const IslandEntry> islands) {
  std::vector<Entry> list;
  for (const IslandEntry& island : islands) {
    if (island.files.credits.empty()) continue;
    std::string file = std::format("islands/{}/credits.toml", island.info.slug);
    Entry entry{"Art", std::string(island.info.name), {}, {}, {}};
    eachTable(parse(island.files.credits, file), "art", file, [&](const toml::table& art) {
      entry.credits.push_back({field(art, "by", file), {field(art, "made", file)}, field(art, "became", file),
                               field(art, "license", file)});
    });
    if (!entry.credits.empty()) list.push_back(std::move(entry));
  }

  const std::string_view file = "client/credits/credits.toml";
  toml::table table = parse(appCredits(), file);
  for (auto [array, group] : {std::pair{"idea", "Ideas"}, {"font", "Font"}, {"library", "Libraries"}}) {
    eachTable(table, array, file, [&](const toml::table& item) {
      Entry entry{group, field(item, "name", file),
                  {{field(item, "by", file), texts(item, "work"), field(item, "gives", file), {}}},
                  field(item, "license", file, true), {}};
      if (std::string name = field(item, "notice", file, true); !name.empty()) {
        entry.notice = notice(name);
        if (entry.notice.empty()) throw std::runtime_error(std::format("{}: there's no notice called {}.", file, name));
      }
      list.push_back(std::move(entry));
    });
  }
  return list;
}

}  // namespace archipelago::credits
