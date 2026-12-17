#pragma once
// Process discovery, spawning and reaping. Linux only.
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tcg::platform {

// Makes orphaned descendants (Wine double-forks the Client) re-parent to this process, so
// it stays the Client's ancestor and may read /proc/<pid>/mem under ptrace_scope=1.
bool enableSubreaper();
void reapChildren();

bool alive(int pid);
std::string readCmdline(int pid);
std::string readComm(int pid);
int parentPid(int pid);

// First process whose comm equals `comm` and whose cmdline contains `marker`.
std::optional<int> findProcess(std::string_view comm, std::string_view marker);
// True when `ancestor` is `pid` or one of its ancestors.
bool isAncestor(int ancestor, int pid);

struct SpawnOptions {
  std::vector<std::string> argv;
  std::vector<std::pair<std::string, std::string>> env;  // added/overridden variables
  std::string cwd;
  std::string logPath;  // stdout+stderr appended here; empty = /dev/null
  bool newSession = true;
};
int spawn(const SpawnOptions& options);  // returns pid, throws std::runtime_error

struct RunResult {
  int exitCode = -1;
  std::string output;
};
// Runs a short command, capturing stdout. Kills it after `timeout`.
RunResult run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout = std::chrono::seconds(5),
              const std::string& stdinData = {});

void terminate(int pid, bool force = false);

}  // namespace tcg::platform
