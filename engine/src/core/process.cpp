#include <archipelago/core/process.hpp>

#include <SDL3/SDL.h>

#include <stdexcept>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace archipelago {
namespace {

std::vector<const char*> argv(const std::vector<std::string>& arguments) {
  std::vector<const char*> pointers;
  for (const std::string& argument : arguments) pointers.push_back(argument.c_str());
  pointers.push_back(nullptr);
  return pointers;
}

}  // namespace

std::filesystem::path currentExecutable() {
#if defined(_WIN32)
  wchar_t path[MAX_PATH * 4];
  DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
  return std::filesystem::path(std::wstring(path, length));
#else
  return std::filesystem::read_symlink("/proc/self/exe");
#endif
}

unsigned long currentProcessId() {
#if defined(_WIN32)
  return GetCurrentProcessId();
#else
  return static_cast<unsigned long>(getpid());
#endif
}

void allowToTakeFocus(unsigned long processId) {
#if defined(_WIN32)
  AllowSetForegroundWindow(static_cast<DWORD>(processId));
#else
  (void)processId;
#endif
}

int runCommand(const std::vector<std::string>& arguments, std::string& output) {
  std::vector<const char*> args = argv(arguments);
  SDL_PropertiesID properties = SDL_CreateProperties();
  SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
  SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
  SDL_Process* process = SDL_CreateProcessWithProperties(properties);
  SDL_DestroyProperties(properties);
  if (!process) {
    output = "Couldn't start " + arguments.front() + ": " + SDL_GetError();
    return -1;
  }
  std::size_t size = 0;
  int exitCode = -1;
  void* data = SDL_ReadProcess(process, &size, &exitCode);
  output.assign(static_cast<const char*>(data), size);
  SDL_free(data);
  SDL_DestroyProcess(process);
  return exitCode;
}

Process::Process(const std::vector<std::string>& arguments) {
  std::vector<const char*> args = argv(arguments);
  SDL_PropertiesID properties = SDL_CreateProperties();
  SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
  process_ = SDL_CreateProcessWithProperties(properties);
  SDL_DestroyProperties(properties);
  if (!process_) throw std::runtime_error("Couldn't start " + arguments.front() + ": " + SDL_GetError());
}

unsigned long Process::id() const {
  return static_cast<unsigned long>(
      SDL_GetNumberProperty(SDL_GetProcessProperties(static_cast<SDL_Process*>(process_)), SDL_PROP_PROCESS_PID_NUMBER, 0));
}

Process::~Process() { SDL_DestroyProcess(static_cast<SDL_Process*>(process_)); }

bool Process::finished() {
  if (!finished_ && SDL_WaitProcess(static_cast<SDL_Process*>(process_), false, &exitCode_)) finished_ = true;
  return finished_;
}

}  // namespace archipelago
