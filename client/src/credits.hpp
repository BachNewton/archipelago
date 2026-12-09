#pragma once

#include <archipelago/engine/island.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

// What the launcher's credits page shows: the people whose work the app is built on. The art in
// the build's islands, the ideas the engine follows, the font and the libraries, each with who
// made it and what it gives The Archipelago, and the license notice its license asks to ship with
// the app.
namespace archipelago::credits {

// One maker's part in an entry.
struct Credit {
  std::string by;
  std::vector<std::string> work;  // what they made: a paper, an asset; none when the entry's name says it
  std::string gives;              // what it gives The Archipelago
  std::string terms;  // for art: the license it's under, briefly
};

// One line in the page's list.
struct Entry {
  std::string group;  // the heading it's listed under: "Art", "Ideas", "Font" or "Libraries"
  std::string name;
  std::vector<Credit> credits;
  std::string license;      // the license whose notice ships with the app, if any
  std::string_view notice;  // its notice
};

// Everything the page lists, in order: the art of each of these islands that has any, the ideas,
// the font, then the libraries. Throws if a credits file is malformed or names a notice the app
// doesn't have.
std::vector<Entry> load(std::span<const IslandEntry> islands);

// Generated with the client: client/credits/credits.toml, and every notice it may name, by file name.
std::string_view appCredits();
std::string_view notice(std::string_view file);

}  // namespace archipelago::credits
