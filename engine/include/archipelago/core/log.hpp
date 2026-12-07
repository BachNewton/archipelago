#pragma once

#include <cstdio>
#include <format>
#include <string>
#include <utility>

namespace archipelago::log {

template <class... Args>
void info(std::format_string<Args...> format, Args&&... args) {
  std::string line = std::format(format, std::forward<Args>(args)...);
  std::fprintf(stdout, "%s\n", line.c_str());
  std::fflush(stdout);
}

template <class... Args>
void warn(std::format_string<Args...> format, Args&&... args) {
  std::string line = std::format(format, std::forward<Args>(args)...);
  std::fprintf(stderr, "warning: %s\n", line.c_str());
}

template <class... Args>
void error(std::format_string<Args...> format, Args&&... args) {
  std::string line = std::format(format, std::forward<Args>(args)...);
  std::fprintf(stderr, "error: %s\n", line.c_str());
}

}  // namespace archipelago::log
