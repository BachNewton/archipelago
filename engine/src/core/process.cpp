#include <archipelago/core/process.hpp>

#include <SDL3/SDL.h>

#include <algorithm>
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

#if !defined(_WIN32)
std::vector<const char*> argv(const std::vector<std::string>& arguments) {
  std::vector<const char*> pointers;
  for (const std::string& argument : arguments) pointers.push_back(argument.c_str());
  pointers.push_back(nullptr);
  return pointers;
}
#endif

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

#if defined(_WIN32)
namespace {

// A command line Windows splits back into exactly these arguments.
std::wstring commandLine(const std::vector<std::string>& arguments) {
  std::wstring line;
  for (const std::string& argument : arguments) {
    std::wstring text(MultiByteToWideChar(CP_UTF8, 0, argument.data(), static_cast<int>(argument.size()), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, argument.data(), static_cast<int>(argument.size()), text.data(), static_cast<int>(text.size()));
    if (!line.empty()) line += L' ';
    if (!text.empty() && text.find_first_of(L" \t\"") == std::wstring::npos) {
      line += text;
      continue;
    }
    line += L'"';
    std::size_t slashes = 0;
    for (wchar_t c : text) {
      if (c == L'\\') {
        ++slashes;
      } else if (c == L'"') {
        line.append(slashes * 2 + 1, L'\\');
        line += c;
        slashes = 0;
      } else {
        line.append(slashes, L'\\');
        line += c;
        slashes = 0;
      }
    }
    line.append(slashes * 2, L'\\');
    line += L'"';
  }
  return line;
}

}  // namespace

// On Windows, programs are started with no console window of their own: a console program started
// by one without a visible console, such as the launcher started from a closed terminal, otherwise
// opens a window of its own, which takes the player's focus.
int runCommand(const std::vector<std::string>& arguments, std::string& output) {
  SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE readEnd = nullptr, writeEnd = nullptr;
  if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0)) {
    output = "Couldn't start " + arguments.front() + ": no pipe";
    return -1;
  }
  SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
  HANDLE nothing = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
  STARTUPINFOW startup{sizeof(STARTUPINFOW)};
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = nothing;
  startup.hStdOutput = writeEnd;
  startup.hStdError = writeEnd;
  PROCESS_INFORMATION started{};
  std::wstring line = commandLine(arguments);
  BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &started);
  CloseHandle(writeEnd);
  if (nothing != INVALID_HANDLE_VALUE) CloseHandle(nothing);
  if (!ok) {
    CloseHandle(readEnd);
    output = "Couldn't start " + arguments.front() + ": error " + std::to_string(GetLastError());
    return -1;
  }
  output.clear();
  char buffer[4096];
  DWORD read = 0;
  while (ReadFile(readEnd, buffer, sizeof(buffer), &read, nullptr) && read > 0) output.append(buffer, read);
  CloseHandle(readEnd);
  WaitForSingleObject(started.hProcess, INFINITE);
  DWORD exitCode = 0;
  GetExitCodeProcess(started.hProcess, &exitCode);
  CloseHandle(started.hThread);
  CloseHandle(started.hProcess);
  return static_cast<int>(exitCode);
}

Process::Process(const std::vector<std::string>& arguments) {
  // It shares this program's console when there's one to see; otherwise it runs with none.
  DWORD flags = GetConsoleWindow() ? 0 : CREATE_NO_WINDOW;
  STARTUPINFOW startup{sizeof(STARTUPINFOW)};
  PROCESS_INFORMATION started{};
  std::wstring line = commandLine(arguments);
  if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &startup, &started)) {
    throw std::runtime_error("Couldn't start " + arguments.front() + ": error " + std::to_string(GetLastError()));
  }
  CloseHandle(started.hThread);
  process_ = started.hProcess;
  id_ = started.dwProcessId;
}

unsigned long Process::id() const { return id_; }

Process::~Process() { CloseHandle(static_cast<HANDLE>(process_)); }

bool Process::finished() {
  if (!finished_ && WaitForSingleObject(static_cast<HANDLE>(process_), 0) == WAIT_OBJECT_0) {
    DWORD code = 0;
    GetExitCodeProcess(static_cast<HANDLE>(process_), &code);
    exitCode_ = static_cast<int>(code);
    finished_ = true;
  }
  return finished_;
}

Feed::Feed(const std::vector<std::string>& arguments) {
  SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE readEnd = nullptr, writeEnd = nullptr;
  if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0)) throw std::runtime_error("Couldn't start " + arguments.front() + ": no pipe");
  SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0);
  // Its output goes where this program's does: the same handles, made inheritable.
  auto shared = [](DWORD which) {
    HANDLE handle = GetStdHandle(which), copy = nullptr;
    if (handle && handle != INVALID_HANDLE_VALUE) DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS);
    return copy;
  };
  STARTUPINFOW startup{sizeof(STARTUPINFOW)};
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = readEnd;
  startup.hStdOutput = shared(STD_OUTPUT_HANDLE);
  startup.hStdError = shared(STD_ERROR_HANDLE);
  PROCESS_INFORMATION started{};
  std::wstring line = commandLine(arguments);
  BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &started);
  DWORD error = GetLastError();
  CloseHandle(readEnd);
  if (startup.hStdOutput) CloseHandle(startup.hStdOutput);
  if (startup.hStdError) CloseHandle(startup.hStdError);
  if (!ok) {
    CloseHandle(writeEnd);
    throw std::runtime_error("Couldn't start " + arguments.front() + ": error " + std::to_string(error));
  }
  CloseHandle(started.hThread);
  process_ = started.hProcess;
  input_ = writeEnd;
}

Feed::~Feed() {
  if (input_) CloseHandle(static_cast<HANDLE>(input_));
  if (process_) {
    WaitForSingleObject(static_cast<HANDLE>(process_), INFINITE);
    CloseHandle(static_cast<HANDLE>(process_));
  }
}

bool Feed::write(const void* data, std::size_t size) {
  const char* bytes = static_cast<const char*>(data);
  while (size > 0) {
    DWORD written = 0;
    DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(size, 1u << 30));
    if (!WriteFile(static_cast<HANDLE>(input_), bytes, chunk, &written, nullptr) || written == 0) return false;
    bytes += written;
    size -= written;
  }
  return true;
}

int Feed::finish() {
  CloseHandle(static_cast<HANDLE>(input_));
  input_ = nullptr;
  WaitForSingleObject(static_cast<HANDLE>(process_), INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(static_cast<HANDLE>(process_), &code);
  CloseHandle(static_cast<HANDLE>(process_));
  process_ = nullptr;
  return static_cast<int>(code);
}

#else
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


Feed::Feed(const std::vector<std::string>& arguments) {
  std::vector<const char*> args = argv(arguments);
  SDL_PropertiesID properties = SDL_CreateProperties();
  SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
  process_ = SDL_CreateProcessWithProperties(properties);
  SDL_DestroyProperties(properties);
  if (!process_) throw std::runtime_error("Couldn't start " + arguments.front() + ": " + SDL_GetError());
  input_ = SDL_GetProcessInput(static_cast<SDL_Process*>(process_));
}

Feed::~Feed() {
  if (process_) {
    if (input_) SDL_CloseIO(static_cast<SDL_IOStream*>(input_));
    SDL_WaitProcess(static_cast<SDL_Process*>(process_), true, nullptr);
    SDL_DestroyProcess(static_cast<SDL_Process*>(process_));
  }
}

bool Feed::write(const void* data, std::size_t size) {
  return SDL_WriteIO(static_cast<SDL_IOStream*>(input_), data, size) == size;
}

int Feed::finish() {
  SDL_CloseIO(static_cast<SDL_IOStream*>(input_));
  input_ = nullptr;
  int exitCode = -1;
  SDL_WaitProcess(static_cast<SDL_Process*>(process_), true, &exitCode);
  SDL_DestroyProcess(static_cast<SDL_Process*>(process_));
  process_ = nullptr;
  return exitCode;
}
#endif

}  // namespace archipelago
