#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace archipelago {

// Runs a command and waits for it, with no window of its own. Everything it prints lands in
// `output`. Returns its exit code, or -1 if it couldn't start.
int runCommand(const std::vector<std::string>& arguments, std::string& output);

// This program's own executable, and its process id.
std::filesystem::path currentExecutable();
unsigned long currentProcessId();

// Lets another process bring its window to the front. Windows only lets the program the
// player is using pass the front to another, so the launcher passes it to an island it starts,
// and an island passes it back to the launcher as it quits. Elsewhere this does nothing.
void allowToTakeFocus(unsigned long processId);

// A program running alongside this one, such as an island the launcher started. It shares this
// program's console, and keeps running if this one ends first. On Windows, started by a program
// with no console to see, it gets no console window of its own.
class Process {
 public:
  // Throws if the program can't start.
  explicit Process(const std::vector<std::string>& arguments);
  ~Process();
  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;

  // Whether it has ended, without waiting.
  bool finished();
  int exitCode() const { return exitCode_; }
  unsigned long id() const;

 private:
  void* process_ = nullptr;
  unsigned long id_ = 0;
  bool finished_ = false;
  int exitCode_ = 0;
};

// A program this one feeds through its standard input, as the video writer feeds ffmpeg frames.
// What it prints goes where this program's own output goes. On Windows it gets no window of its
// own.
class Feed {
 public:
  // Throws if the program can't start.
  explicit Feed(const std::vector<std::string>& arguments);
  ~Feed();
  Feed(const Feed&) = delete;
  Feed& operator=(const Feed&) = delete;

  // Whether all of it was taken.
  bool write(const void* data, std::size_t size);
  // Ends its input and waits for it to finish. Returns its exit code.
  int finish();

 private:
  void* process_ = nullptr;
  void* input_ = nullptr;
};

}  // namespace archipelago
