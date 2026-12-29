/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "cli/NodeTool.h"
#ifdef _WIN32
#include <windows.h>
#include "cli/CliUtils.h"
#else
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>

namespace pagx::cli {
namespace fs = std::filesystem;

static std::string EnvironmentValue(const char* name) {
#ifdef _WIN32
  auto wideName = UTF8ToWide(name);
  DWORD size = GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
  if (size == 0) return {};
  std::vector<wchar_t> buffer(size);
  DWORD length = GetEnvironmentVariableW(wideName.c_str(), buffer.data(), size);
  if (length == 0 || length >= size) return {};
  return WideToUTF8(std::wstring(buffer.data(), length));
#else
  const char* value = std::getenv(name);
  return value ? value : "";
#endif
}

std::string CurrentExecutablePath() {
  std::error_code ec;
  fs::path executable;
#ifdef _WIN32
  std::vector<wchar_t> buffer(32768);
  DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size()) return {};
  executable = std::wstring(buffer.data(), length);
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> buffer(size);
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
  executable = buffer.data();
#else
  executable = fs::read_symlink("/proc/self/exe", ec);
  if (ec) return {};
#endif
  auto result = fs::canonical(executable, ec);
  return ec ? std::string() : result.u8string();
}

std::string NodeExecutablePath() {
  auto node = EnvironmentValue("PAGX_NODE_BIN");
  return node.empty() ? "node" : node;
}

static bool IsRegularFile(const fs::path& path) {
  std::error_code ec;
  return fs::is_regular_file(path, ec) && !ec;
}

static std::string AbsoluteToolPath(const fs::path& path) {
  std::error_code ec;
  auto result = fs::absolute(path, ec);
  return ec ? std::string() : result.u8string();
}

std::string ResolveHTMLTool(const char* environment, const char* bundledEntry,
                            const char* sourceEntry) {
  auto configured = EnvironmentValue(environment);
  if (!configured.empty()) {
    auto file = fs::u8path(configured);
    return IsRegularFile(file) ? AbsoluteToolPath(file) : std::string();
  }
  const auto executable = fs::u8path(CurrentExecutablePath());
  if (!executable.empty()) {
    auto parent = executable.parent_path();
    // Standalone layout and npm's bin/<platform>-<arch>/pagx layout.
    for (int depth = 0; depth < 3; ++depth) {
      auto file = parent / "html-snapshot" / bundledEntry;
      if (IsRegularFile(file)) return AbsoluteToolPath(file);
      parent = parent.parent_path();
    }
  }
  std::error_code ec;
  auto cwd = fs::current_path(ec);
  if (ec) return {};
  auto relative = fs::path("tools") / "html-snapshot" / sourceEntry;
  if (IsRegularFile(cwd / relative)) return AbsoluteToolPath(cwd / relative);
  for (const auto& start : {cwd, executable.parent_path()}) {
    auto current = start;
    for (int depth = 0; depth < 8 && !current.empty(); ++depth) {
      if (fs::exists(current / ".git", ec) && !ec) {
        if (IsRegularFile(current / relative)) return AbsoluteToolPath(current / relative);
        break;
      }
      auto parent = current.parent_path();
      if (parent == current) break;
      current = parent;
    }
  }
  return {};
}

#ifdef _WIN32
static BOOL WINAPI HandleConsoleSignal(DWORD event) {
  // Node shares the console and handles these events; let it finish cleanup.
  return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;
}
#endif

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
static int CaptureNodeOutput(char* const* argv, std::string& output) {
  int streams[2] = {};
  if (pipe(streams) != 0) return 1;
  auto pid = fork();
  if (pid == 0) {
    close(streams[0]);
    if (dup2(streams[1], STDOUT_FILENO) == -1) _exit(1);
    if (streams[1] != STDOUT_FILENO) close(streams[1]);
    execvp(argv[0], argv);
    _exit(127);
  }
  close(streams[1]);
  if (pid < 0) {
    close(streams[0]);
    return 1;
  }
  char buffer[16384];
  ssize_t length = 0;
  while (true) {
    length = read(streams[0], buffer, sizeof(buffer));
    if (length < 0 && errno == EINTR) continue;
    if (length <= 0) break;
    output.append(buffer, static_cast<size_t>(length));
  }
  close(streams[0]);
  int status = 0;
  while (waitpid(pid, &status, 0) == -1) {
    if (errno != EINTR) return 1;
  }
  if (length < 0 || !WIFEXITED(status)) return 1;
  return WEXITSTATUS(status);
}
#endif

int RunNodeTool(const std::string& script, const std::vector<std::string>& arguments,
                std::string* output) {
  if (output) output->clear();
  std::vector<std::string> args = {NodeExecutablePath(), script};
  args.insert(args.end(), arguments.begin(), arguments.end());
#ifdef _WIN32
  std::wstring command;
  for (const auto& arg : args) {
    auto wide = UTF8ToWide(arg);
    if (!arg.empty() && wide.empty()) {
      std::cerr << "pagx: invalid UTF-8 in Node runtime arguments\n";
      return 1;
    }
    if (!command.empty()) command += L" ";
    command += QuoteWindowsArg(wide);
  }
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!job ||
      !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
    if (job) CloseHandle(job);
    std::cerr << "pagx: failed to configure Node process lifetime\n";
    return 1;
  }
  HANDLE readPipe = nullptr;
  HANDLE writePipe = nullptr;
  if (output) {
    SECURITY_ATTRIBUTES security = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    if (!CreatePipe(&readPipe, &writePipe, &security, 0) ||
        !SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0)) {
      if (readPipe) CloseHandle(readPipe);
      if (writePipe) CloseHandle(writePipe);
      CloseHandle(job);
      return 1;
    }
  }
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  startup.hStdOutput = output ? writePipe : GetStdHandle(STD_OUTPUT_HANDLE);
  startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
  PROCESS_INFORMATION process = {};
  if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr,
                      nullptr, &startup, &process)) {
    auto error = GetLastError();
    if (output) {
      CloseHandle(readPipe);
      CloseHandle(writePipe);
    }
    CloseHandle(job);
    std::cerr << "pagx: failed to start Node (Windows error " << error
              << "); install Node.js or set PAGX_NODE_BIN\n";
    return 1;
  }
  if (output) CloseHandle(writePipe);
  if (!AssignProcessToJobObject(job, process.hProcess)) {
    if (output) CloseHandle(readPipe);
    TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(job);
    std::cerr << "pagx: failed to attach Node process to cleanup job\n";
    return 1;
  }
  SetConsoleCtrlHandler(HandleConsoleSignal, TRUE);
  ResumeThread(process.hThread);
  CloseHandle(process.hThread);
  bool readFailed = false;
  if (output) {
    char buffer[16384];
    DWORD length = 0;
    while (true) {
      if (!ReadFile(readPipe, buffer, sizeof(buffer), &length, nullptr)) {
        readFailed = GetLastError() != ERROR_BROKEN_PIPE;
        break;
      }
      if (!length) break;
      output->append(buffer, length);
    }
    CloseHandle(readPipe);
  }
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  SetConsoleCtrlHandler(HandleConsoleSignal, FALSE);
  CloseHandle(process.hProcess);
  CloseHandle(job);
  return readFailed ? 1 : static_cast<int>(code);
#elif defined(__EMSCRIPTEN__)
  return 1;
#else
  std::vector<char*> argv;
  for (auto& arg : args) argv.push_back(arg.data());
  argv.push_back(nullptr);
  if (output) return CaptureNodeOutput(argv.data(), *output);
  execvp(argv[0], argv.data());
  std::cerr << "pagx: failed to start Node: " << std::strerror(errno)
            << "; install Node.js or set PAGX_NODE_BIN\n";
  return 1;
#endif
}

}  // namespace pagx::cli
